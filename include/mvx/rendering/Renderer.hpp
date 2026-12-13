// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <memory>
#include <string_view>
#include <type_traits>
#include <vector>

#include <mvx/core/Geometry2D.hpp>

#include <mvx/core/Ids.hpp>
#include <mvx/core/Logger.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/rendering/Export.hpp>
#include <mvx/rendering/GpuMeshCache.hpp>
#include <mvx/rendering/RenderQueue.hpp>
#include <mvx/rendering/RenderScene.hpp>
#include <mvx/rendering/RenderView.hpp>
#include <mvx/rendering/Types.hpp>

namespace mvx {

/// Counters reported for every rendered frame (profiling hook).
class PeelTargets;

struct FrameStats {
    std::uint32_t passesExecuted = 0;
    std::uint32_t passesSkipped = 0;
    std::uint32_t drawCalls = 0;
    std::uint32_t queueEntries = 0;
    std::uint32_t meshUploads = 0;
    bool sceneReextracted = false;
    bool graphRecompiled = false;
    /// A renderer has work in flight (for example volume bricks still streaming in) and wants another frame
    /// even though nothing in the scene changed. Hosts that render on demand should schedule one.
    bool redrawRequested = false;
    double cpuMilliseconds = 0.0;
};

/// The image a frame is rendered into. For OffscreenTarget use fromOffscreen().
struct RenderTargetInfo {
    Size size;
    rhi::Texture* color = nullptr;
    rhi::TextureRenderTarget* clearTarget = nullptr;
    rhi::TextureRenderTarget* loadTarget = nullptr;
    rhi::RenderPassDescriptor* renderPassDescriptor = nullptr;
    int sampleCount = 1;                              ///< MSAA samples of the render targets
    rhi::TextureRenderTarget* resolveTarget = nullptr; ///< set when sampleCount > 1: resolves into `color`
    rhi::Texture* depth = nullptr;                     ///< the targets' depth texture (needed by OIT)

    [[nodiscard]] static RenderTargetInfo fromOffscreen(const OffscreenTarget& t)
    {
        return {t.size(),        t.colorTexture(),          t.clearTarget(), t.loadTarget(),
                t.renderPassDescriptor(), t.sampleCount(), t.resolveTarget(),       t.depthStencil()};
    }
};

struct RendererTraits {
    RendererId id;
    std::string_view name;
    /// Renderers are invoked in ascending drawOrder; ties by registration order.
    int drawOrder = 0;
};

/// Passed to IRenderer::prepare().
class FramePrepareContext {
public:
    FramePrepareContext(GraphicsContext& graphics, rhi::ResourceUpdateBatch* updates, const RenderView& view,
                        GpuMeshCache& meshes, rhi::RenderPassDescriptor* rp, RenderQueueSet& queues,
                        std::uint64_t frameIndex, Log log, FrameStats& stats, int sampleCount = 1,
                        rhi::RenderPassDescriptor* oitRp = nullptr, PeelTargets* peel = nullptr)
        : m_graphics(graphics), m_updates(updates), m_view(view), m_meshes(meshes), m_rp(rp), m_queues(queues),
          m_frameIndex(frameIndex), m_log(std::move(log)), m_stats(stats), m_sampleCount(sampleCount), m_oitRp(oitRp), m_peel(peel)
    {
    }
    [[nodiscard]] GraphicsContext& graphics() const noexcept { return m_graphics; }
    /// Resource updates recorded here are submitted before any pass executes.
    [[nodiscard]] rhi::ResourceUpdateBatch* updates() const noexcept { return m_updates; }
    [[nodiscard]] const RenderView& view() const noexcept { return m_view; }
    [[nodiscard]] GpuMeshCache& meshes() const noexcept { return m_meshes; }
    /// Compatible with every render target the built-in passes use; create pipelines against it.
    [[nodiscard]] rhi::RenderPassDescriptor* renderPassDescriptor() const noexcept { return m_rp; }
    /// Non-null when weighted blended OIT is active this frame: pipelines for
    /// translucent geometry must target it (two colour outputs, see mesh_oit.frag)
    /// and be submitted to categories::OitTransparent.
    [[nodiscard]] rhi::RenderPassDescriptor* oitRenderPassDescriptor() const noexcept { return m_oitRp; }
    /// Non-null when depth peeling is active this frame: translucent geometry goes to
    /// categories::Peeled and its pipelines target peel->renderPassDescriptor().
    [[nodiscard]] PeelTargets* peelTargets() const noexcept { return m_peel; }
    /// MSAA sample count pipelines must use (rhi::GraphicsPipeline::setSampleCount).
    [[nodiscard]] int sampleCount() const noexcept { return m_sampleCount; }
    [[nodiscard]] std::uint64_t frameIndex() const noexcept { return m_frameIndex; }
    [[nodiscard]] const Log& log() const noexcept { return m_log; }

    /// Schedules work. `payload` is returned to the renderer in render().
    void submit(RenderCategory category, std::uint64_t sortKey, std::uint32_t payload)
    {
        m_queues.queue(category).add({sortKey, m_currentRenderer, payload});
        ++m_stats.queueEntries;
    }
    /// Asks the host for another frame although the scene did not change (see FrameStats::redrawRequested).
    void requestRedraw() noexcept { m_stats.redrawRequested = true; }
    /// Engine use.
    void setCurrentRenderer(std::uint32_t index) noexcept { m_currentRenderer = index; }

private:
    GraphicsContext& m_graphics;
    rhi::ResourceUpdateBatch* m_updates;
    const RenderView& m_view;
    GpuMeshCache& m_meshes;
    rhi::RenderPassDescriptor* m_rp;
    RenderQueueSet& m_queues;
    std::uint64_t m_frameIndex;
    Log m_log;
    FrameStats& m_stats;
    std::uint32_t m_currentRenderer = 0;
    int m_sampleCount = 1;
    rhi::RenderPassDescriptor* m_oitRp = nullptr;
    PeelTargets* m_peel = nullptr;
};

/// Passed to IRenderer::render(); valid only inside a render pass.
class RenderContext {
public:
    RenderContext(GraphicsContext& graphics, rhi::CommandBuffer* cb, const RenderView& view,
                  rhi::RenderPassDescriptor* rp, FrameStats& stats, PeelTargets* peel = nullptr, int peelLayer = -1)
        : m_graphics(graphics), m_cb(cb), m_view(view), m_rp(rp), m_stats(stats), m_peel(peel), m_peelLayer(peelLayer)
    {
    }
    [[nodiscard]] GraphicsContext& graphics() const noexcept { return m_graphics; }
    [[nodiscard]] rhi::CommandBuffer* commandBuffer() const noexcept { return m_cb; }
    [[nodiscard]] const RenderView& view() const noexcept { return m_view; }
    [[nodiscard]] rhi::RenderPassDescriptor* renderPassDescriptor() const noexcept { return m_rp; }
    /// While drawing categories::Peeled: the targets and the layer being rendered (0 = nearest); otherwise
    /// nullptr and -1.
    [[nodiscard]] PeelTargets* peel() const noexcept { return m_peel; }
    [[nodiscard]] int peelLayer() const noexcept { return m_peelLayer; }
    /// Renderers report draws so FrameStats stays accurate.
    void countDraw(std::uint32_t n = 1) const noexcept { m_stats.drawCalls += n; }

private:
    GraphicsContext& m_graphics;
    rhi::CommandBuffer* m_cb;
    const RenderView& m_view;
    rhi::RenderPassDescriptor* m_rp;
    FrameStats& m_stats;
    PeelTargets* m_peel;
    int m_peelLayer;
};

/// Draws a kind of data. Only `render` is mandatory.
///
/// Lifecycle (render-owning thread): initialize -> {prepare, render}* ->
/// releaseResources. After a graphics-context loss the engine calls
/// releaseResources and then initialize again on the new device.
class IRenderer {
public:
    virtual ~IRenderer() = default;
    [[nodiscard]] virtual RendererTraits traits() const = 0;
    virtual void initialize(GraphicsContext&) {}
    /// Upload data, build per-draw records, submit queue entries.
    virtual void prepare(const RenderScene&, FramePrepareContext&) {}
    /// Record draw commands for this renderer's slice of the queue.
    virtual void render(RenderContext& context, const RenderQueue& queue) = 0;
    virtual void releaseResources(GraphicsContext&) {}
};

/// Everything a renderer constructor may want to be injected with.
struct RendererFactoryContext {
    Log log;
    std::shared_ptr<IMeshProvider> meshProvider;
};

/// Instance-owned set of renderers. No globals; every engine has its own.
class MVX_RENDERING_EXPORT RendererRegistry {
public:
    RendererRegistry() = default;
    RendererRegistry(const RendererRegistry&) = delete;
    RendererRegistry& operator=(const RendererRegistry&) = delete;

    /// Fails with Duplicate when the RendererId is already registered, and with
    /// InvalidArgument for an invalid id.
    [[nodiscard]] Result<IRenderer*> add(std::unique_ptr<IRenderer> renderer);

    template<class T, class... Args>
    [[nodiscard]] Result<T*> emplace(Args&&... args)
    {
        auto r = add(std::make_unique<T>(std::forward<Args>(args)...));
        if (!r)
            return r.error();
        return static_cast<T*>(r.value());
    }

    [[nodiscard]] std::size_t size() const noexcept { return m_renderers.size(); }
    [[nodiscard]] IRenderer* at(std::size_t index) const { return m_renderers[index].get(); }
    [[nodiscard]] IRenderer* find(RendererId id) const;
    /// Indices into at(), sorted by (drawOrder, registration order).
    [[nodiscard]] const std::vector<std::uint32_t>& drawOrder() const noexcept { return m_order; }

    void initializeAll(GraphicsContext& graphics);
    void releaseAll(GraphicsContext& graphics);

private:
    std::vector<std::unique_ptr<IRenderer>> m_renderers;
    std::vector<std::uint32_t> m_order;
    bool m_initialized = false;
};

} // namespace mvx
