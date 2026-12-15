// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/graphics/GraphicsContext.hpp>

#include <algorithm>
#include <mutex>

namespace mvx {

namespace {

rhi::DeviceCreateInfo toCreateInfo(const GraphicsConfig& c)
{
    rhi::DeviceCreateInfo info;
    info.applicationName = c.applicationName;
    info.validation = c.validationEnabled;
    info.debugMarkers = c.debugMarkers;
    info.pipelineCachePath = c.pipelineCachePath;
    info.adapterIndex = c.adapterIndex;
    info.instanceExtensions = c.instanceExtensions;
    info.deviceExtensions = c.deviceExtensions;
    info.queueFamilyCanPresent = c.queueFamilyCanPresent;
    return info;
}

/// VkDevice handle -> the SharedGpuResources of the adopted contexts over it (weak: the last context
/// to go frees the device wrapper). Leaked on purpose so it outlives static destruction order issues.
struct AdoptRegistry {
    std::mutex mutex;
    std::map<void*, std::weak_ptr<SharedGpuResources>> byDevice;
};
AdoptRegistry& adoptRegistry()
{
    static auto* r = new AdoptRegistry;
    return *r;
}

} // namespace

SharedGpuResources::~SharedGpuResources()
{
    if (m_adoptedKey) {
        AdoptRegistry& reg = adoptRegistry();
        std::lock_guard lock(reg.mutex);
        const auto it = reg.byDevice.find(m_adoptedKey);
        if (it != reg.byDevice.end() && it->second.expired()) // a newer owner of the handle keeps its entry
            reg.byDevice.erase(it);
    }
    m_caches.clear();   // weak references: nothing to free, but nothing may outlive the device below
    m_device.reset();
}

bool SharedGpuResources::ownsDevice() const noexcept { return m_device && m_device->ownsDevice(); }

std::size_t SharedGpuResources::liveCacheCount() const
{
    std::lock_guard lock(m_mutex);
    std::size_t n = 0;
    for (const auto& [k, w] : m_caches)
        n += w.expired() ? 0 : 1;
    return n;
}

std::shared_ptr<void> SharedGpuResources::acquireImpl(std::type_index type, const void* key,
                                                       const std::function<std::shared_ptr<void>()>& make)
{
    std::lock_guard lock(m_mutex);
    const auto k = std::make_pair(type, key);
    auto it = m_caches.find(k);
    if (it != m_caches.end()) {
        if (auto alive = it->second.lock())
            return alive;
    }
    std::shared_ptr<void> created = make();
    if (!created)
        return nullptr;
    for (auto e = m_caches.begin(); e != m_caches.end();)   // drop entries of caches that are gone
        e = e->second.expired() && e->first != k ? m_caches.erase(e) : std::next(e);
    m_caches[k] = created;
    return created;
}

std::vector<AdapterInfo> GraphicsContext::enumerateAdapters(const GraphicsConfig& config)
{
    std::vector<AdapterInfo> out;
    for (const auto& a : rhi::Device::enumerateAdapters(toCreateInfo(config)))
        out.push_back({a.index, a.info.deviceName, a.info.deviceType == rhi::DriverInfo::Discrete});
    return out;
}

Result<std::unique_ptr<GraphicsContext>> GraphicsContext::createOwned(const GraphicsConfig& config, Log log)
{
    if (config.backend != Backend::Vulkan)
        return makeError(ErrorCode::Unsupported, "only the Vulkan backend is supported");

    std::unique_ptr<GraphicsContext> ctx(new GraphicsContext);
    ctx->m_log = log.withCategory("graphics");
    ctx->m_ownership = ContextOwnership::Owned;
    ctx->m_shared.reset(new SharedGpuResources);

    rhi::DeviceCreateInfo info = toCreateInfo(config);
    SharedGpuResources* hub = ctx->m_shared.get();
    const Log ctxLog = ctx->m_log;
    info.messageCallback = [hub, ctxLog](int severity, const std::string& message) {
        if (severity == 3) { // notice from MVX itself, not a validation finding
            ctxLog.warning(message);
        } else if (severity >= 1) {
            hub->m_validationCount.fetch_add(1);
            if (severity >= 2)
                ctxLog.error("vulkan: " + message);
            else
                ctxLog.warning("vulkan: " + message);
        }
    };

    std::string error;
    hub->m_device = rhi::Device::create(info, &error);
    ctx->m_device = hub->m_device.get();
    hub->m_thread = std::this_thread::get_id();
    if (!ctx->m_device) {
        if (config.adapterIndex >= 0 && config.adapterIndex >= static_cast<int>(enumerateAdapters(config).size()))
            return makeError(ErrorCode::InvalidConfiguration, error.empty() ? "adapterIndex out of range" : error);
        return makeError(ErrorCode::GraphicsInitFailed, error.empty() ? "Vulkan device creation failed" : error);
    }
    hub->m_validationActive = config.validationEnabled && ctx->m_device->validationActive();
    ctx->queryCapabilities();
    ctx->attach();
    ctx->m_log.info("Vulkan device created on '" + ctx->m_caps.deviceName + "'" +
                    (hub->m_validationActive ? " (validation on)" : ""));
    return ctx;
}

Result<std::unique_ptr<GraphicsContext>> GraphicsContext::adopt(const rhi::NativeDeviceHandles& handles, Log log)
{
    std::unique_ptr<GraphicsContext> ctx(new GraphicsContext);
    ctx->m_log = log.withCategory("graphics");
    ctx->m_ownership = ContextOwnership::Borrowed;

    // One rhi::Device per VkDevice: views of one host share it (and its caches). Only sound on the thread
    // the device was adopted on, and when the frame ring is long enough for this host's frames in flight.
    AdoptRegistry& reg = adoptRegistry();
    const std::size_t wantedSlots = static_cast<std::size_t>(std::clamp(handles.hostFramesInFlight + 1, 2, 8));
    if (handles.device) {
        std::lock_guard lock(reg.mutex);
        if (auto it = reg.byDevice.find(handles.device); it != reg.byDevice.end()) {
            if (auto existing = it->second.lock()) {
                if (existing->m_thread == std::this_thread::get_id() && existing->m_slotCount >= wantedSlots) {
                    ctx->m_shared = std::move(existing);
                } else {
                    ctx->m_log.warning("the Vulkan device is already adopted on another thread or with fewer frames in "
                                       "flight; this context gets a device wrapper of its own and shares nothing");
                }
            }
        }
    }
    if (!ctx->m_shared) {
        std::string error;
        auto device = rhi::Device::adopt(handles, &error);
        if (!device)
            return makeError(ErrorCode::GraphicsInitFailed, error.empty() ? "adopting the Vulkan device failed" : error);
        ctx->m_shared.reset(new SharedGpuResources);
        ctx->m_shared->m_device = std::move(device);
        ctx->m_shared->m_thread = std::this_thread::get_id();
        ctx->m_shared->m_slotCount = static_cast<std::size_t>(ctx->m_shared->m_device->resourceLimit(rhi::ResourceLimit::FramesInFlight));
        std::lock_guard lock(reg.mutex);
        auto& slot = reg.byDevice[handles.device];
        if (slot.expired()) { // otherwise a non-shareable twin owns the entry
            slot = ctx->m_shared;
            ctx->m_shared->m_adoptedKey = handles.device;
        }
    }
    ctx->m_device = ctx->m_shared->device();
    ctx->queryCapabilities();
    ctx->attach();
    ctx->m_log.info("adopted Vulkan device '" + ctx->m_caps.deviceName + "'");
    return ctx;
}

Result<std::unique_ptr<GraphicsContext>> GraphicsContext::createShared(std::shared_ptr<SharedGpuResources> resources, Log log)
{
    if (!resources || !resources->device())
        return makeError(ErrorCode::InvalidArgument, "createShared needs the SharedGpuResources of a live device");
    std::unique_ptr<GraphicsContext> ctx(new GraphicsContext);
    ctx->m_log = log.withCategory("graphics");
    ctx->m_ownership = resources->ownsDevice() ? ContextOwnership::Owned : ContextOwnership::Borrowed;
    ctx->m_shared = std::move(resources);
    ctx->m_device = ctx->m_shared->device();
    ctx->queryCapabilities();
    ctx->attach();
    return ctx;
}

void GraphicsContext::attach() noexcept
{
    m_shared->m_views.fetch_add(1);
    m_attached = true;
}

void GraphicsContext::queryCapabilities()
{
    const rhi::DriverInfo info = m_device->driverInfo();
    m_caps.deviceName = info.deviceName;
    m_caps.discreteGpu = info.deviceType == rhi::DriverInfo::Discrete;
    m_caps.compute = m_device->isFeatureSupported(rhi::Feature::Compute);
    m_caps.threeDimensionalTextures = m_device->isFeatureSupported(rhi::Feature::ThreeDimensionalTextures);
    m_caps.nonFillPolygonMode = m_device->isFeatureSupported(rhi::Feature::NonFillPolygonMode);
    m_caps.timestamps = m_device->isFeatureSupported(rhi::Feature::Timestamps);
    m_caps.multiView = m_device->isFeatureSupported(rhi::Feature::MultiView);
    m_caps.maxTextureSize = m_device->resourceLimit(rhi::ResourceLimit::TextureSizeMax);
    m_caps.maxColorAttachments = m_device->resourceLimit(rhi::ResourceLimit::MaxColorAttachments);
    m_caps.framesInFlight = m_device->resourceLimit(rhi::ResourceLimit::FramesInFlight);
    m_caps.uniformBufferAlignment = m_device->ubufAlignment();
}

GraphicsContext::~GraphicsContext()
{
    // The device and its resources go away with the last context/cache using the SharedGpuResources. An
    // owned device is destroyed then; an adopted one is only detached (its Vulkan objects stay with the host).
    if (m_attached)
        m_shared->m_views.fetch_sub(1);
    m_shared.reset();
}

namespace {

Error frameError(rhi::Device::FrameOpResult r, const char* what)
{
    switch (r) {
    case rhi::Device::FrameOpDeviceLost: return makeError(ErrorCode::Internal, std::string("device lost in ") + what);
    case rhi::Device::FrameOpSwapChainOutOfDate: return makeError(ErrorCode::Unsupported, "swapchain out of date");
    default: return makeError(ErrorCode::Internal, std::string(what) + " failed");
    }
}

} // namespace

Result<rhi::CommandBuffer*> GraphicsContext::beginOffscreenFrame()
{
    rhi::CommandBuffer* cb = nullptr;
    const auto r = m_device->beginOffscreenFrame(&cb);
    if (r != rhi::Device::FrameOpSuccess)
        return frameError(r, "beginOffscreenFrame (is a frame already active, or is the context adopted without a queue?)");
    return cb;
}

Result<void> GraphicsContext::endOffscreenFrame()
{
    const auto r = m_device->endOffscreenFrame();
    if (r != rhi::Device::FrameOpSuccess)
        return frameError(r, "endOffscreenFrame");
    return {};
}

Result<rhi::CommandBuffer*> GraphicsContext::beginHostedFrame(void* vkCommandBuffer)
{
    rhi::CommandBuffer* cb = nullptr;
    const auto r = m_device->beginHostedFrame(vkCommandBuffer, &cb, this);
    if (r != rhi::Device::FrameOpSuccess)
        return frameError(r, "beginHostedFrame");
    return cb;
}

Result<void> GraphicsContext::endHostedFrame()
{
    const auto r = m_device->endHostedFrame();
    if (r != rhi::Device::FrameOpSuccess)
        return frameError(r, "endHostedFrame");
    return {};
}

Result<rhi::CommandBuffer*> GraphicsContext::beginSwapChainFrame(rhi::SwapChain& sc)
{
    rhi::CommandBuffer* cb = nullptr;
    const auto r = m_device->beginFrame(&sc, &cb);
    if (r != rhi::Device::FrameOpSuccess)
        return frameError(r, "beginFrame");
    return cb;
}

Result<void> GraphicsContext::endSwapChainFrame(rhi::SwapChain& sc)
{
    const auto r = m_device->endFrame(&sc);
    if (r != rhi::Device::FrameOpSuccess)
        return frameError(r, "endFrame");
    return {};
}

} // namespace mvx
