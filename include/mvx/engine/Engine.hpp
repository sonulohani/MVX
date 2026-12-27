// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <mvx/core/Image.hpp>

#include <mvx/engine/EngineConfig.hpp>
#include <mvx/engine/Export.hpp>
#include <mvx/geometry/MeshProvider.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/rendering/ABufferTargets.hpp>
#include <mvx/rendering/GpuMeshCache.hpp>
#include <mvx/rendering/MeshPicker.hpp>
#include <mvx/rendering/OitTargets.hpp>
#include <mvx/rendering/OpaqueDepth.hpp>
#include <mvx/rendering/PeelTargets.hpp>
#include <mvx/rendering/RenderGraph.hpp>
#include <mvx/rendering/Renderer.hpp>
#include <mvx/rendering/SceneExtractor.hpp>
#include <mvx/scene/Scene.hpp>

namespace mvx {

class EngineBuilder;

/// Per-call (per-view / per-frame) options.
struct RenderOptions {
    /// Receives the rendered image (read back from the target colour texture).
    std::function<void(Image)> readback;
    std::uint32_t layerMask = 0xFFFFFFFFu;
    /// World-space clip planes (at most RenderView::kMaxClipPlanes, extra ones are
    /// ignored with a warning). Geometry on the negative side is discarded.
    std::vector<ClipPlane> clipPlanes;
    std::uint32_t viewIndex = 0;
    double timeSeconds = 0.0;
};

/// Coordinates graphics context, renderers, extraction, the render graph and
/// frame execution. It is a coordinator: each concern lives in its own module.
///
/// Thread affinity: all methods except extract() belong to the render-owning
/// thread (the thread that built the engine, unless the host moves it). extract()
/// must run on the thread that owns the Scene. See docs/threading_model.md.
struct PickOptions {
    Size viewport;   ///< size of the view the pixel refers to (the size you render at)
    Point pixel;     ///< top-left origin
    std::uint32_t layerMask = 0xFFFFFFFFu;
    std::vector<ClipPlane> clipPlanes;   ///< same meaning as RenderOptions::clipPlanes
    /// What to pick and how. The default targets are meshes, CSG and custom renderers, as before volumes and
    /// annotations became pickable; set PickTargets::All to include those.
    PickQuery query = PickQuery::forTargets(PickTargets::Geometry);
};

/// The outcome of one pick recorded with Engine::pickHitsHosted().
struct PickAnswer {
    std::vector<PickHit> hits; ///< ordered by pickHitBefore(), at most PickQuery::maxHits
    bool failed = false;       ///< a readback did not happen (device lost), or `error` is set
    std::string error{};       ///< why a source could not be picked
};

class MVX_ENGINE_EXPORT Engine {
public:
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    [[nodiscard]] const EngineConfig& config() const noexcept { return m_config; }
    /// Switches the translucency mode (and the peel layer count, clamped to 1..8) between frames. Takes effect
    /// with the next render. The render graph must contain the translucent passes of every mode (the default
    /// graphs of a single mode do not; use makeCsgRenderGraph() or addTranslucentPassesForAllModes()), otherwise the
    /// other modes draw nothing for translucent surfaces. WeightedBlended and DepthPeeling still need a
    /// single-sampled target; otherwise the engine falls back to Sorted with a warning.
    void setTransparency(TransparencyMode mode, int depthPeelLayers);
    /// Like setTransparency(mode, depthPeelLayers), and also the A-buffer pool size (RenderConfig::aBufferNodesPerPixel,
    /// clamped to 1..64).
    void setTransparency(TransparencyMode mode, int depthPeelLayers, int aBufferNodesPerPixel);
    /// The mode the last frame actually used: config().rendering.transparency, or Sorted when the target or the
    /// device could not support it.
    [[nodiscard]] TransparencyMode effectiveTransparency() const noexcept { return m_effectiveMode; }
    /// A-buffer statistics (pool use, dropped fragments; one or more frames late). All zero while the A-buffer
    /// is not in use.
    [[nodiscard]] ABufferStats aBufferStats() const noexcept { return m_aBuffer ? m_aBuffer->stats() : ABufferStats{}; }
    [[nodiscard]] GraphicsContext& graphics() noexcept { return *m_graphics; }
    /// Device-wide GPU state of this engine's device (pass it to EngineBuilder::useSharedResources, or use
    /// EngineBuilder::shareResourcesWith, to let another engine share meshes, volumes and accounting).
    [[nodiscard]] const std::shared_ptr<SharedGpuResources>& sharedResources() const noexcept { return m_graphics->sharedResources(); }
    [[nodiscard]] IMeshProvider& meshProvider() noexcept { return *m_meshProvider; }
    /// The built-in in-memory provider, or nullptr when the application injected its own.
    [[nodiscard]] MeshLibrary* meshLibrary() noexcept { return m_defaultLibrary; }
    [[nodiscard]] RendererRegistry& renderers() noexcept { return m_renderers; }
    /// The GPU mesh cache; shared with every engine on the same device and mesh provider.
    [[nodiscard]] GpuMeshCache& gpuMeshes() noexcept { return *m_meshCache; }
    [[nodiscard]] const SceneExtractor& extractor() const noexcept { return m_extractor; }

    /// Replaces the render pipeline. The graph is compiled immediately; on
    /// error the previous graph stays active.
    [[nodiscard]] Result<void> setRenderGraph(RenderGraph graph);
    [[nodiscard]] const CompiledRenderGraph& compiledGraph() const noexcept { return *m_compiled; }

    /// Scene-owning thread: brings transforms up to date and returns an
    /// immutable snapshot (re-extracted only when the scene changed).
    [[nodiscard]] std::shared_ptr<const SceneRenderData> extract(Scene& scene);
    /// What the last extract() that actually extracted did (incremental or full, reused/redone items).
    [[nodiscard]] const ExtractionStats& lastExtractionStats() const noexcept { return m_extractState.lastStats(); }

    /// Single-threaded convenience: extract() + renderSnapshot().
    [[nodiscard]] Result<FrameStats> render(Scene& scene, Entity camera, const RenderTargetInfo& target,
                                            const RenderOptions& options = {});
    /// Renders a snapshot with an engine-managed offscreen frame.
    [[nodiscard]] Result<FrameStats> renderSnapshot(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                                    const RenderTargetInfo& target,
                                                    const RenderOptions& options = {});

    /// Renders into the host's frame: `commandBuffer` belongs to a frame the host
    /// (for example Qt Quick) is recording and must be outside any render pass.
    /// The engine records its passes into it and does not begin or end a frame.
    /// `options.readback` is not supported here. The target usually comes from
    /// `OffscreenTarget::wrap()` over the host's texture.
    [[nodiscard]] Result<FrameStats> renderHosted(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                                  const RenderTargetInfo& target, rhi::CommandBuffer* commandBuffer,
                                                  const RenderOptions& options = {});

    /// GPU picking: the entity of the mesh visible at a pixel, or nullopt when
    /// nothing is there. Runs a small engine-managed offscreen frame, so it is not
    /// available while a host frame is being recorded (renderHosted); see MeshPicker
    /// for the recording-level API.
    [[nodiscard]] Result<std::optional<Entity>> pick(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                                     const PickOptions& options);

    /// Like pick(), but also returns the world-space point on the surface, computed on the GPU.
    [[nodiscard]] Result<std::optional<PickHit>> pickPoint(std::shared_ptr<const SceneRenderData> snapshot,
                                                           Entity camera, const PickOptions& options);

    /// GPU picking inside a host frame (Qt Quick): records the pick into `commandBuffer`
    /// (outside any render pass, usually right after renderHosted) and returns at once.
    /// `done` runs later, when the host's frame completes and the readback is available
    /// (possibly never if the device goes away first); it runs on the render thread.
    [[nodiscard]] Result<void> pickHosted(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                          const PickOptions& options, rhi::CommandBuffer* commandBuffer,
                                          MeshPicker::Callback done);

    /// Like pickPoint(), but returns up to options.query.maxHits hits, ordered by pickHitBefore().
    [[nodiscard]] Result<std::vector<PickHit>> pickHits(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                                        const PickOptions& options);

    /// Like pickHosted(), for all hits. Records into `commandBuffer`, which may belong to a host frame or to a
    /// frame of this engine's GraphicsContext (outside any render pass); `done` runs when that frame's readbacks
    /// complete. Any number of picks may be recorded into one frame.
    [[nodiscard]] Result<void> pickHitsHosted(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                              const PickOptions& options, rhi::CommandBuffer* commandBuffer,
                                              std::function<void(PickAnswer)> done);

    /// GPU memory held for picking (targets and uniform buffers of the mesh picker and the renderers).
    [[nodiscard]] std::uint64_t pickMemoryBytes() const noexcept;

    /// Expires when the engine is destroyed (for helpers that keep a reference to it, such as PickingSystem).
    [[nodiscard]] std::weak_ptr<const void> lifetime() const noexcept { return m_lifetime; }

    /// Releases GPU state (renderers, mesh cache) without touching CPU assets;
    /// call before the graphics device goes away or is recreated.
    void releaseGpuResources();
    /// Re-initializes renderers after releaseGpuResources().
    void restoreGpuResources();

    [[nodiscard]] std::uint64_t framesRendered() const noexcept { return m_frameIndex; }

private:
    friend class EngineBuilder;
    Engine() = default;
    [[nodiscard]] Result<RenderView> pickView(const SceneRenderData& snapshot, Entity camera, const PickOptions& options);
    [[nodiscard]] Result<FrameStats> renderImpl(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                                const RenderTargetInfo& target, rhi::CommandBuffer* hostCb,
                                                const RenderOptions& options);

    EngineConfig m_config;
    Log m_log;
    std::unique_ptr<GraphicsContext> m_graphics;
    std::shared_ptr<IMeshProvider> m_meshProvider;
    MeshLibrary* m_defaultLibrary = nullptr;
    std::shared_ptr<GpuMeshCache> m_meshCache;   // shared with the other engines of the device that use the same provider
    RendererRegistry m_renderers;
    SceneExtractor m_extractor;
    ExtractionState m_extractState;
    std::unique_ptr<OitTargets> m_oit;
    bool m_oitWarned = false;
    std::unique_ptr<PeelTargets> m_peel;
    bool m_peelWarned = false;
    std::unique_ptr<ABufferTargets> m_aBuffer;
    bool m_aBufferWarned = false;
    TransparencyMode m_effectiveMode = TransparencyMode::Sorted;
    [[nodiscard]] ABufferTargets* aBufferFor(const RenderTargetInfo& target);
    std::unique_ptr<OpaqueDepth> m_opaqueDepth;   ///< sampleable opaque depth, created on first use
    [[nodiscard]] PeelTargets* peelFor(const RenderTargetInfo& target);
    [[nodiscard]] OitTargets* oitFor(const RenderTargetInfo& target);
    MeshPicker m_picker;   // after m_graphics: released before the context
    RenderScene m_renderScene;
    RenderQueueSet m_queues;
    std::shared_ptr<CompiledRenderGraph> m_compiled;
    bool m_gpuReleased = false;

    // snapshot cache
    std::shared_ptr<const SceneRenderData> m_cachedSnapshot;
    std::uint32_t m_cachedSceneId = 0;
    std::uint64_t m_cachedSceneVersion = ~0ull;
    bool m_graphJustCompiled = false;

    std::uint64_t m_frameIndex = 0;
    std::shared_ptr<const void> m_lifetime = std::make_shared<char>('\0');
};

} // namespace mvx
