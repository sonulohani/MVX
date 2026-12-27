// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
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
#include <mvx/rendering/OpaqueDepth.hpp>
#include <mvx/rendering/PickTypes.hpp>
#include <mvx/rendering/RenderQueue.hpp>
#include <mvx/rendering/RenderScene.hpp>
#include <mvx/rendering/RenderView.hpp>
#include <mvx/rendering/Types.hpp>

namespace mvx {

class PeelTargets;
class ABufferTargets;

/// Counters reported for every rendered frame (profiling hook).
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
    /// Non-null when the A-buffer is active this frame (TransparencyMode::ABuffer): translucent surfaces append to
    /// its lists from categories::ABufferSurface (pipelines against renderPassDescriptor(), sampleCount() samples,
    /// colour writes off, depth test on, depth writes off, the MVX_ABUFFER shader variant with the bindings of
    /// ABufferTargets::appendBindings()).
    [[nodiscard]] ABufferTargets* aBuffer() const noexcept { return m_aBuffer; }
    /// MSAA sample count pipelines must use (rhi::GraphicsPipeline::setSampleCount).
    [[nodiscard]] int sampleCount() const noexcept { return m_sampleCount; }

    // ---- unified transparency (docs/unified_transparency.md) ----------------------------------------------
    /// The mode in effect this frame: EngineConfig::rendering.transparency, or Sorted when the target or device
    /// cannot support the requested one (the engine logs that once).
    [[nodiscard]] TransparencyMode transparencyMode() const noexcept { return m_mode; }
    /// Render pass descriptor for the pipelines of a *depth-bounded translucent contributor* (a renderer that
    /// integrates its own colour along each pixel, like a volume or the CSG result): the OIT targets' descriptor
    /// (two colour outputs, MVX_OIT shader variant) when transparencyMode() is WeightedBlended, otherwise the view's.
    /// The fragment shader outputs premultiplied colour; blend with One / OneMinusSrcAlpha (OIT: accumulate and
    /// coverage blends as MeshRenderer sets them up; ABuffer: no colour output, the MVX_ABUFFER variant appends to
    /// the contributor lists, see TranslucentRange::aBuffer).
    [[nodiscard]] rhi::RenderPassDescriptor* translucentRenderPassDescriptor() const noexcept
    {
        return m_mode == TransparencyMode::WeightedBlended && m_oitRp ? m_oitRp : m_rp;
    }
    /// Submits a depth-bounded translucent contributor. `sortKey` (sortkey::transparent) orders it against other
    /// objects in Sorted mode; the other modes ignore it. The entry reaches IRenderer::render() in the queue the
    /// mode draws, and RenderContext::translucentRange() describes the depth interval to draw.
    void submitTranslucent(std::uint64_t sortKey, std::uint32_t payload)
    {
        submit(m_mode == TransparencyMode::WeightedBlended ? categories::OitTransparent
               : m_mode == TransparencyMode::DepthPeeling  ? categories::Slab
               : m_mode == TransparencyMode::ABuffer       ? categories::ABufferRanged
                                                           : categories::Transparent,
               sortKey, payload);
    }
    /// Sampleable single-sampled copy of the opaque scene depth (R32F, raw depth-buffer values; 1.0 = nothing),
    /// valid while translucent queues are drawn. Requesting it makes the engine record the copy this frame. When the
    /// target exposes no depth texture a 1.0-filled texture is returned and opaqueDepthAvailable() is false.
    [[nodiscard]] rhi::Texture* opaqueDepthTexture()
    {
        if (!m_opaqueDepth)
            return nullptr;
        rhi::Texture* t = m_opaqueDepth->request(m_targetSize, m_targetDepth, m_sampleCount);
        m_depthAvailable = t != nullptr;
        return t ? t : m_opaqueDepth->fallback();
    }
    [[nodiscard]] bool opaqueDepthAvailable() const noexcept { return m_depthAvailable; }
    /// Engine use.
    void setTransparencyMode(TransparencyMode mode) noexcept { m_mode = mode; }
    void setABuffer(ABufferTargets* aBuffer) noexcept { m_aBuffer = aBuffer; }
    void setOpaqueDepth(OpaqueDepth* depth, Size size, rhi::Texture* targetDepth) noexcept
    {
        m_opaqueDepth = depth;
        m_targetSize = size;
        m_targetDepth = targetDepth;
    }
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
    ABufferTargets* m_aBuffer = nullptr;
    TransparencyMode m_mode = TransparencyMode::Sorted;
    OpaqueDepth* m_opaqueDepth = nullptr;
    Size m_targetSize;
    rhi::Texture* m_targetDepth = nullptr;
    bool m_depthAvailable = false;
};

/// The depth interval a depth-bounded translucent contributor draws (RenderContext::translucentRange()).
/// Depths are depth-buffer values (gl_FragCoord.z); a sample at depth d belongs to the interval when
/// nearDepth < d < min(farDepth, opaque depth).
struct TranslucentRange {
    rhi::Texture* opaqueDepth = nullptr; ///< R32F copy of the opaque depth; always set while translucent queues draw
    rhi::Texture* nearDepth = nullptr;   ///< exclusive lower bound (D32F, per pixel), nullptr = none
    rhi::Texture* farDepth = nullptr;    ///< exclusive upper bound (D32F, per pixel), nullptr = none
    /// True for the last draw of this renderer's entry in this frame's translucent stage (Sorted and OIT: always
    /// true; DepthPeeling: the nearest slab). For per-frame bookkeeping that must run once, after all draws.
    bool last = true;
    /// TransparencyMode::ABuffer: the lists to append to (nullptr otherwise). A contributor appends one fragment
    /// per piece of its interval (premultiplied colour, depth of the piece's midpoint) to the contributor list and
    /// may read the complete surface list to cut its interval at the surfaces (see shaders/common/abuffer.glsl).
    ABufferTargets* aBuffer = nullptr;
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
    /// While drawing entries submitted with FramePrepareContext::submitTranslucent(): the depth interval to draw.
    [[nodiscard]] const TranslucentRange& translucentRange() const noexcept { return m_range; }
    void setTranslucentRange(const TranslucentRange& range) noexcept { m_range = range; }
    /// The A-buffer while TransparencyMode::ABuffer is active (also outside translucentRange() draws), else nullptr.
    [[nodiscard]] ABufferTargets* aBuffer() const noexcept { return m_range.aBuffer; }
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
    TranslucentRange m_range;
};

/// Passed to IRenderer::pick(). `view` describes the full viewport `pixel` refers to (origin top-left).
struct RendererPickRequest {
    GraphicsContext& graphics;
    GpuMeshCache& meshes;
    const SceneRenderData& snapshot;
    const RenderView& view;
    Point pixel;
    rhi::CommandBuffer* commandBuffer;   ///< outside any render pass; record the pick and its readback here
    PickQuery query{};                   ///< what to pick and how (targets, tolerance, volume policy ...)
    /// Set (when non-null) to report that data under the pick cannot be picked: the query then fails with this
    /// text instead of answering as if nothing were there. Write it only during pickHits().
    std::string* unsupported = nullptr;
};

/// Receives a renderer's pick answer: its nearest visible hit at the pixel, or nullopt.
using RendererPickCallback = std::function<void(std::optional<PickHit>)>;
/// Receives all hits of a renderer for one query (at most query.maxHits, any order).
using RendererPickHitsCallback = std::function<void(std::vector<PickHit>)>;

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
    /// Called once per rendered frame after every pass has been recorded, outside any render pass (schedule
    /// readbacks, recycle per-frame state).
    virtual void finishFrame(rhi::CommandBuffer* /*commandBuffer*/) {}
    /// GPU picking hook for data that is not an ordinary mesh (CSG results, ...). Called by Engine::pick* for
    /// every registered renderer. Return true after recording a pick into `request.commandBuffer`: `done` must then
    /// run exactly once (usually when the readback completes) with the renderer's nearest visible hit or nullopt;
    /// the engine keeps the hit nearest to the camera among all renderers and the mesh picker. Return false
    /// (the default) when the renderer has nothing to pick; `done` is then never called.
    [[nodiscard]] virtual bool pick(const RendererPickRequest&, RendererPickCallback /*done*/) { return false; }
    /// The kind of data this renderer picks; it is only asked when the query's targets include it.
    [[nodiscard]] virtual PickTargets pickTargets() const { return PickTargets::Custom; }
    /// GPU memory held for picking (profiling).
    [[nodiscard]] virtual std::uint64_t pickMemoryBytes() const { return 0; }
    /// Lets a renderer add information to other renderers' hits (a segmentation labels volume hits). Called for
    /// every registered renderer whatever its pickTargets(), while the pick is recorded; the returned function,
    /// if any, runs once on the ordered hits before the query is answered. It must own what it reads.
    [[nodiscard]] virtual std::function<void(std::vector<PickHit>&)> pickPostProcessor(const RendererPickRequest&)
    {
        return {};
    }
    /// Like pick(), for renderers that can report several hits (query.maxHits). The engine calls this one; the
    /// default forwards to pick(). The same rules apply: return true and run `done` exactly once, or return false.
    [[nodiscard]] virtual bool pickHits(const RendererPickRequest& request, RendererPickHitsCallback done)
    {
        return pick(request, [done = std::move(done)](std::optional<PickHit> hit) {
            std::vector<PickHit> hits;
            if (hit)
                hits.push_back(std::move(*hit));
            done(std::move(hits));
        });
    }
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
