// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/graphics/GraphicsContext.hpp>

namespace mvx {

namespace {

rhi::DeviceCreateInfo toCreateInfo(const GraphicsConfig& c)
{
    rhi::DeviceCreateInfo info;
    info.applicationName = c.applicationName;
    info.validation = c.validationEnabled;
    info.debugMarkers = c.debugMarkers;
    info.adapterIndex = c.adapterIndex;
    info.instanceExtensions = c.instanceExtensions;
    info.deviceExtensions = c.deviceExtensions;
    info.queueFamilyCanPresent = c.queueFamilyCanPresent;
    return info;
}

} // namespace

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

    rhi::DeviceCreateInfo info = toCreateInfo(config);
    GraphicsContext* raw = ctx.get();
    info.messageCallback = [raw](int severity, const std::string& message) {
        if (severity == 3) { // notice from MVX itself, not a validation finding
            raw->m_log.warning(message);
        } else if (severity >= 1) {
            raw->m_validationCount.fetch_add(1);
            if (severity >= 2)
                raw->m_log.error("vulkan: " + message);
            else
                raw->m_log.warning("vulkan: " + message);
        }
    };

    std::string error;
    ctx->m_device = rhi::Device::create(info, &error);
    if (!ctx->m_device) {
        if (config.adapterIndex >= 0 && config.adapterIndex >= static_cast<int>(enumerateAdapters(config).size()))
            return makeError(ErrorCode::InvalidConfiguration, error.empty() ? "adapterIndex out of range" : error);
        return makeError(ErrorCode::GraphicsInitFailed, error.empty() ? "Vulkan device creation failed" : error);
    }
    ctx->m_validationActive = config.validationEnabled && ctx->m_device->validationActive();
    ctx->queryCapabilities();
    ctx->m_log.info("Vulkan device created on '" + ctx->m_caps.deviceName + "'" +
                    (ctx->m_validationActive ? " (validation on)" : ""));
    return ctx;
}

Result<std::unique_ptr<GraphicsContext>> GraphicsContext::adopt(const rhi::NativeDeviceHandles& handles, Log log)
{
    std::unique_ptr<GraphicsContext> ctx(new GraphicsContext);
    ctx->m_log = log.withCategory("graphics");
    ctx->m_ownership = ContextOwnership::Borrowed;
    std::string error;
    ctx->m_device = rhi::Device::adopt(handles, &error);
    if (!ctx->m_device)
        return makeError(ErrorCode::GraphicsInitFailed, error.empty() ? "adopting the Vulkan device failed" : error);
    ctx->queryCapabilities();
    ctx->m_log.info("adopted Vulkan device '" + ctx->m_caps.deviceName + "'");
    return ctx;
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
    // Resources are released by the device. An owned device is destroyed here; an adopted one is only
    // detached (its Vulkan objects stay with the host).
    m_device.reset();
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
    const auto r = m_device->beginHostedFrame(vkCommandBuffer, &cb);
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
