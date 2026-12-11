// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/graphics/GraphicsContext.hpp>

#include <algorithm>
#include <cstring>
#include <mutex>

#include <QVulkanInstance>
#include <QtGui/qguiapplication.h>
#include <rhi/qrhi_platform.h>

namespace mvx {

namespace {

// QVulkanInstance only accepts a plain function pointer as debug filter, so
// validation messages are routed through this small registry. It is the only
// process-wide state in the graphics module and exists solely for the
// optional validation layer.
struct ValidationSink {
    std::uint64_t id;
    Log log;
    std::atomic<std::uint64_t>* counter;
};

std::mutex g_sinkMutex;
std::vector<ValidationSink> g_sinks;
std::uint64_t g_nextSinkId = 1;

bool validationFilter(VkDebugReportFlagsEXT flags, VkDebugReportObjectTypeEXT, uint64_t, size_t, int32_t,
                      const char* layerPrefix, const char* message)
{
    // Qt routes VK_EXT_debug_utils messages through this filter with flags == 0
    // (severity is not forwarded), so anything that reaches us counts as a
    // problem. The layer only reports warnings/errors here.
    (void)flags;
    const char* text0 = message ? message : "";
    // Known Qt 6.12 QRhi-internal issue, not caused by MVX: textures are created
    // with initialLayout PREINITIALIZED and optimal tiling. Logged, not counted.
    const bool knownQtIssue = std::strstr(text0, "VUID-VkImageCreateInfo-initialLayout-12478") != nullptr;
    const bool isError = !knownQtIssue;
    std::lock_guard lock(g_sinkMutex);
    for (auto& s : g_sinks) {
        if (!knownQtIssue)
            s.counter->fetch_add(1);
        const std::string text = std::string(layerPrefix ? layerPrefix : "vk") + ": " + (message ? message : "");
        if (isError)
            s.log.error(text);
        else
            s.log.warning(text);
    }
    return false; // let Qt print it too
}

} // namespace

std::vector<AdapterInfo> GraphicsContext::enumerateAdapters()
{
    std::vector<AdapterInfo> out;
    QVulkanInstance inst;
    inst.setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
    if (!inst.create())
        return out;
    QRhiVulkanInitParams params;
    params.inst = &inst;
    const auto adapters = QRhi::enumerateAdapters(QRhi::Vulkan, &params);
    int i = 0;
    for (auto* a : adapters) {
        const QRhiDriverInfo info = a->info();
        out.push_back({i++, info.deviceName.toStdString(), info.deviceType == QRhiDriverInfo::DiscreteDevice});
    }
    qDeleteAll(adapters);
    return out;
}

Result<std::unique_ptr<GraphicsContext>> GraphicsContext::createOwned(const GraphicsConfig& config, Log log)
{
    if (config.backend != Backend::Vulkan)
        return makeError(ErrorCode::Unsupported, "only the Vulkan backend is supported");
    if (!QGuiApplication::instance())
        return makeError(ErrorCode::GraphicsInitFailed,
                         "an owned graphics context requires a QGuiApplication (QVulkanInstance needs a platform integration)");

    std::unique_ptr<GraphicsContext> ctx(new GraphicsContext);
    ctx->m_log = log.withCategory("graphics");
    ctx->m_ownership = ContextOwnership::Owned;
    ctx->m_instance = std::make_unique<QVulkanInstance>();
    QVulkanInstance& inst = *ctx->m_instance;

    inst.setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
    if (config.validationEnabled) {
        const QByteArray layer = "VK_LAYER_KHRONOS_validation";
        const auto layers = inst.supportedLayers();
        const bool available = std::any_of(layers.begin(), layers.end(),
                                           [&](const QVulkanLayer& l) { return l.name == layer; });
        if (available) {
            inst.setLayers({layer});
            ctx->m_validationActive = true;
        } else {
            ctx->m_log.warning("validation requested but VK_LAYER_KHRONOS_validation is not installed");
        }
    }

    if (ctx->m_validationActive) {
        std::lock_guard lock(g_sinkMutex);
        ctx->m_validationSinkId = g_nextSinkId++;
        g_sinks.push_back({ctx->m_validationSinkId, ctx->m_log, &ctx->m_validationCount});
        inst.installDebugOutputFilter(&validationFilter);
    }

    if (!inst.create())
        return makeError(ErrorCode::GraphicsInitFailed, "QVulkanInstance::create failed (is a Vulkan driver installed?)");

    QRhiVulkanInitParams params;
    params.inst = &inst;

    QRhi::Flags flags;
    if (config.debugMarkers)
        flags |= QRhi::EnableDebugMarkers;

    // Adapter selection.
    const auto adapters = QRhi::enumerateAdapters(QRhi::Vulkan, &params);
    if (adapters.isEmpty())
        return makeError(ErrorCode::GraphicsInitFailed, "no Vulkan adapters found");
    int chosen = -1;
    if (config.adapterIndex >= 0) {
        if (config.adapterIndex >= adapters.size()) {
            qDeleteAll(adapters);
            return makeError(ErrorCode::InvalidConfiguration,
                             "adapterIndex " + std::to_string(config.adapterIndex) + " out of range (" +
                                 std::to_string(adapters.size()) + " adapters)");
        }
        chosen = config.adapterIndex;
    } else {
        chosen = 0;
        for (int i = 0; i < adapters.size(); ++i)
            if (adapters[i]->info().deviceType == QRhiDriverInfo::DiscreteDevice) {
                chosen = i;
                break;
            }
    }
    ctx->m_rhi = QRhi::create(QRhi::Vulkan, &params, flags, nullptr, adapters[chosen]);
    qDeleteAll(adapters);
    if (!ctx->m_rhi)
        return makeError(ErrorCode::GraphicsInitFailed, "QRhi::create(Vulkan) failed");

    ctx->queryCapabilities();
    ctx->m_log.info("Vulkan QRhi created on '" + ctx->m_caps.deviceName + "'" +
                    (ctx->m_validationActive ? " (validation on)" : ""));
    return ctx;
}

Result<std::unique_ptr<GraphicsContext>> GraphicsContext::borrow(QRhi* rhi, Log log)
{
    if (!rhi)
        return makeError(ErrorCode::InvalidArgument, "borrow(): null QRhi");
    if (rhi->backend() != QRhi::Vulkan)
        return makeError(ErrorCode::Unsupported,
                         std::string("the host QRhi uses the '") + rhi->backendName() + "' backend; MVX requires Vulkan");
    std::unique_ptr<GraphicsContext> ctx(new GraphicsContext);
    ctx->m_log = log.withCategory("graphics");
    ctx->m_ownership = ContextOwnership::Borrowed;
    ctx->m_rhi = rhi;
    ctx->queryCapabilities();
    ctx->m_log.info("borrowed Vulkan QRhi on '" + ctx->m_caps.deviceName + "'");
    return ctx;
}

void GraphicsContext::queryCapabilities()
{
    const QRhiDriverInfo info = m_rhi->driverInfo();
    m_caps.deviceName = info.deviceName.toStdString();
    m_caps.discreteGpu = info.deviceType == QRhiDriverInfo::DiscreteDevice;
    m_caps.compute = m_rhi->isFeatureSupported(QRhi::Compute);
    m_caps.threeDimensionalTextures = m_rhi->isFeatureSupported(QRhi::ThreeDimensionalTextures);
    m_caps.nonFillPolygonMode = m_rhi->isFeatureSupported(QRhi::NonFillPolygonMode);
    m_caps.timestamps = m_rhi->isFeatureSupported(QRhi::Timestamps);
    m_caps.multiView = m_rhi->isFeatureSupported(QRhi::MultiView);
    m_caps.maxTextureSize = m_rhi->resourceLimit(QRhi::TextureSizeMax);
    m_caps.maxColorAttachments = m_rhi->resourceLimit(QRhi::MaxColorAttachments);
    m_caps.framesInFlight = m_rhi->resourceLimit(QRhi::FramesInFlight);
    m_caps.uniformBufferAlignment = m_rhi->ubufAlignment();
}

GraphicsContext::~GraphicsContext()
{
    if (m_ownership == ContextOwnership::Owned) {
        delete m_rhi; // before the QVulkanInstance member goes away
        m_rhi = nullptr;
        if (m_validationSinkId) {
            std::lock_guard lock(g_sinkMutex);
            std::erase_if(g_sinks, [&](const ValidationSink& s) { return s.id == m_validationSinkId; });
        }
    }
}

std::uint64_t GraphicsContext::validationMessageCount() const noexcept
{
    return m_validationCount.load();
}

Result<QRhiCommandBuffer*> GraphicsContext::beginOffscreenFrame()
{
    if (m_inFrame)
        return makeError(ErrorCode::InvalidArgument, "an offscreen frame is already active");
    QRhiCommandBuffer* cb = nullptr;
    const auto r = m_rhi->beginOffscreenFrame(&cb);
    if (r != QRhi::FrameOpSuccess)
        return makeError(ErrorCode::Internal, r == QRhi::FrameOpDeviceLost ? "device lost in beginOffscreenFrame"
                                                                           : "beginOffscreenFrame failed");
    m_inFrame = true;
    return cb;
}

Result<void> GraphicsContext::endOffscreenFrame()
{
    if (!m_inFrame)
        return makeError(ErrorCode::InvalidArgument, "no offscreen frame is active");
    m_inFrame = false;
    const auto r = m_rhi->endOffscreenFrame();
    if (r != QRhi::FrameOpSuccess)
        return makeError(ErrorCode::Internal, r == QRhi::FrameOpDeviceLost ? "device lost in endOffscreenFrame"
                                                                           : "endOffscreenFrame failed");
    return {};
}

} // namespace mvx
