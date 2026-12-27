// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <algorithm>
#include <mvx/engine/Engine.hpp>
#include <mvx/core/Profiler.hpp>

#include <chrono>

#include <mvx/rendering/RenderPassContext.hpp>

#include "PickDispatch.hpp"

namespace mvx {

namespace {
Mat4 toMat4(const Mat4f& q)
{
    Mat4 m;
    for (std::size_t i = 0; i < 16; ++i)
        m.m[i] = q.m[i]; // both column-major
    return m;
}
} // namespace

Engine::~Engine()
{
    if (m_graphics) {
        // The mesh cache may be shared with other engines: dropping our reference frees it with the last user.
        if (!m_gpuReleased)
            m_renderers.releaseAll(*m_graphics);
    }
    // members are destroyed in reverse order: the graphics context goes last.
}

Result<void> Engine::setRenderGraph(RenderGraph graph)
{
    auto compiled = graph.compile();
    if (!compiled)
        return compiled.error();
    for (const auto& w : compiled.value().warnings())
        m_log.warning(w);
    m_compiled = std::make_shared<CompiledRenderGraph>(std::move(compiled).value());
    m_graphJustCompiled = true;
    return {};
}

void Engine::setTransparency(TransparencyMode mode, int depthPeelLayers)
{
    setTransparency(mode, depthPeelLayers, m_config.rendering.aBufferNodesPerPixel);
}

void Engine::setTransparency(TransparencyMode mode, int depthPeelLayers, int aBufferNodesPerPixel)
{
    depthPeelLayers = std::clamp(depthPeelLayers, 1, 8);
    aBufferNodesPerPixel = std::clamp(aBufferNodesPerPixel, 1, ABufferTargets::kMaxNodesPerPixel);
    if (m_config.rendering.transparency == mode && m_config.rendering.depthPeelLayers == depthPeelLayers &&
        m_config.rendering.aBufferNodesPerPixel == aBufferNodesPerPixel)
        return;
    m_config.rendering.transparency = mode;
    m_config.rendering.depthPeelLayers = depthPeelLayers;
    m_config.rendering.aBufferNodesPerPixel = aBufferNodesPerPixel;
    // The targets of the previous mode are rebuilt on demand (oitFor / peelFor / aBufferFor); a peel target also
    // rebuilds when only the layer count changed, the A-buffer when only its pool size did.
    m_oit.reset();
    m_peel.reset();
    m_aBuffer.reset();
    m_oitWarned = false;
    m_peelWarned = false;
    m_aBufferWarned = false;
}

std::shared_ptr<const SceneRenderData> Engine::extract(Scene& scene)
{
    scene.updateTransforms();
    if (m_cachedSnapshot && m_cachedSceneId == scene.id() && m_cachedSceneVersion == scene.version())
        return m_cachedSnapshot;
    // The engine owns the scene's change tracking: commit() hands over what changed since the previous
    // extraction, so only those entities are redone (a foreign commit() just causes one full extraction).
    const SceneChangeSet changes = scene.commit();
    m_cachedSnapshot = m_extractor.extract(scene, m_extractState, changes);
    m_cachedSceneId = scene.id();
    m_cachedSceneVersion = scene.version();
    return m_cachedSnapshot;
}

Result<FrameStats> Engine::render(Scene& scene, Entity camera, const RenderTargetInfo& target,
                                  const RenderOptions& options)
{
    const bool cached = m_cachedSnapshot && m_cachedSceneId == scene.id() && m_cachedSceneVersion == scene.version();
    auto snapshot = extract(scene);
    auto result = renderSnapshot(std::move(snapshot), camera, target, options);
    if (result)
        result.value().sceneReextracted = !cached;
    return result;
}

Result<FrameStats> Engine::renderSnapshot(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                          const RenderTargetInfo& target, const RenderOptions& options)
{
    return renderImpl(std::move(snapshot), camera, target, nullptr, options);
}

Result<FrameStats> Engine::renderHosted(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                        const RenderTargetInfo& target, rhi::CommandBuffer* commandBuffer,
                                        const RenderOptions& options)
{
    if (!commandBuffer)
        return makeError(ErrorCode::InvalidArgument, "renderHosted needs the host's command buffer");
    if (options.readback)
        return makeError(ErrorCode::Unsupported, "readback is not available for host-managed frames");
    return renderImpl(std::move(snapshot), camera, target, commandBuffer, options);
}

OitTargets* Engine::oitFor(const RenderTargetInfo& target)
{
    if (m_config.rendering.transparency != TransparencyMode::WeightedBlended)
        return nullptr;
    if (m_oit && m_oit->size() == target.size && m_oit->depth() == target.depth)
        return m_oit.get();
    m_oit.reset();
    m_peel.reset();
    std::string why;
    if (target.sampleCount != 1)
        why = "the render target is multisampled";
    else if (!target.depth)
        why = "the render target does not expose its depth texture";
    else if (auto r = OitTargets::create(*m_graphics, target.size, target.depth); r)
        m_oit = std::move(r).value();
    else
        why = r.error().message;
    if (!m_oit && !m_oitWarned) {
        m_log.warning("weighted blended OIT unavailable (" + why + "); drawing translucent meshes sorted");
        m_oitWarned = true;
    }
    return m_oit.get();
}

PeelTargets* Engine::peelFor(const RenderTargetInfo& target)
{
    if (m_config.rendering.transparency != TransparencyMode::DepthPeeling)
        return nullptr;
    const int layers = m_config.rendering.depthPeelLayers;
    if (m_peel && m_peel->size() == target.size && m_peel->opaqueDepth() == target.depth && m_peel->layers() == layers)
        return m_peel.get();
    m_peel.reset();
    std::string why;
    if (target.sampleCount != 1)
        why = "the render target is multisampled";
    else if (!target.depth)
        why = "the render target does not expose its depth texture";
    else if (auto r = PeelTargets::create(*m_graphics, target.size, target.depth, layers); r)
        m_peel = std::move(r).value();
    else
        why = r.error().message;
    if (!m_peel && !m_peelWarned) {
        m_log.warning("depth peeling unavailable (" + why + "); drawing translucent meshes sorted");
        m_peelWarned = true;
    }
    return m_peel.get();
}

ABufferTargets* Engine::aBufferFor(const RenderTargetInfo& target)
{
    if (m_config.rendering.transparency != TransparencyMode::ABuffer)
        return nullptr;
    const int nodes = m_config.rendering.aBufferNodesPerPixel;
    if (m_aBuffer && m_aBuffer->size() == target.size && m_aBuffer->sampleCount() == target.sampleCount)
        return m_aBuffer.get();
    m_aBuffer.reset();
    std::string why;
    if (auto r = ABufferTargets::create(*m_graphics, target.size, nodes, target.sampleCount); r)
        m_aBuffer = std::move(r).value();
    else
        why = r.error().message;
    if (!m_aBuffer && !m_aBufferWarned) {
        m_log.warning("A-buffer unavailable (" + why + "); drawing translucent meshes sorted");
        m_aBufferWarned = true;
    }
    return m_aBuffer.get();
}

Result<FrameStats> Engine::renderImpl(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                      const RenderTargetInfo& target, rhi::CommandBuffer* hostCb,
                                      const RenderOptions& options)
{
    const auto t0 = std::chrono::steady_clock::now();
    if (!snapshot)
        return makeError(ErrorCode::InvalidArgument, "null snapshot");
    if (m_gpuReleased)
        return makeError(ErrorCode::NotInitialized, "GPU resources were released; call restoreGpuResources()");
    if (!target.color || !target.clearTarget || !target.loadTarget || !target.renderPassDescriptor)
        return makeError(ErrorCode::InvalidArgument, "incomplete render target");
    if (target.sampleCount > 1 && !target.resolveTarget)
        return makeError(ErrorCode::InvalidArgument, "a multisampled render target needs a resolve target");

    auto viewResult = RenderView::fromSnapshot(*snapshot, camera, target.size.width(), target.size.height(),
                                               toMat4(m_graphics->clipSpaceCorrection()));
    if (!viewResult)
        return viewResult.error();
    RenderView view = std::move(viewResult).value();
    view.layerMask = options.layerMask;
    view.clearColor = m_config.rendering.clearColor;
    if (options.clipPlanes.size() > static_cast<std::size_t>(RenderView::kMaxClipPlanes))
        m_log.warning("more clip planes than supported; extra planes are ignored");
    view.clipPlaneCount = static_cast<int>(std::min<std::size_t>(options.clipPlanes.size(), RenderView::kMaxClipPlanes));
    for (int i = 0; i < view.clipPlaneCount; ++i)
        view.clipPlanes[i] = options.clipPlanes[static_cast<std::size_t>(i)];

    // Host-managed: the caller owns the frame and its command buffer (outside any
    // render pass). Otherwise the engine runs its own offscreen frame.
    rhi::CommandBuffer* cb = hostCb;
    if (!cb) {
        auto cbResult = m_graphics->beginOffscreenFrame();
        if (!cbResult)
            return cbResult.error();
        cb = cbResult.value();
    }

    OitTargets* oit = oitFor(target);
    PeelTargets* peel = peelFor(target);
    ABufferTargets* aBuffer = aBufferFor(target);
    const TransparencyMode mode = oit       ? TransparencyMode::WeightedBlended
                                  : peel    ? TransparencyMode::DepthPeeling
                                  : aBuffer ? TransparencyMode::ABuffer
                                            : TransparencyMode::Sorted;   // what the target and device allow
    m_effectiveMode = mode;
    if (!m_opaqueDepth)
        m_opaqueDepth = std::make_unique<OpaqueDepth>(*m_graphics);
    m_opaqueDepth->beginFrame();

    FrameStats stats;
    stats.graphRecompiled = std::exchange(m_graphJustCompiled, false);
    const std::uint64_t uploadsBefore = m_meshCache->uploadCount();
    const std::uint64_t deferredBefore = m_meshCache->deferredCount();
    const std::uint64_t frameIndex = m_frameIndex++;
    const FrameInfo frame{frameIndex, options.timeSeconds, options.viewIndex};

    MVX_PROFILE_ZONE("frame.total");
    m_renderScene.apply(snapshot);
    m_meshCache->beginFrame(frameIndex);
    m_queues.clear();

    rhi::Device* rhi = m_graphics->rhi();
    rhi::ResourceUpdateBatch* updates = rhi->nextResourceUpdateBatch();
    FramePrepareContext prep(*m_graphics, updates, view, *m_meshCache, target.renderPassDescriptor, m_queues,
                             frameIndex, m_log, stats, target.sampleCount,
                             oit ? oit->renderPassDescriptor() : nullptr, peel);
    prep.setTransparencyMode(mode);
    prep.setABuffer(aBuffer);
    prep.setOpaqueDepth(m_opaqueDepth.get(), target.size, target.depth);
    if (aBuffer)
        aBuffer->beginFrame(updates);   // resets the node counter before anything appends
    {
        MVX_PROFILE_ZONE("frame.prepare");
        for (std::uint32_t index : m_renderers.drawOrder()) {
            prep.setCurrentRenderer(index);
            m_renderers.at(index)->prepare(m_renderScene, prep);
        }
        m_queues.sortAll();
    }
    cb->resourceUpdate(updates);

    RenderPassContext passContext(*m_graphics, cb, view, target, m_renderers, m_queues, m_renderScene, frame, stats,
                                  m_compiled->viewColor(), m_compiled->viewDepth());
    passContext.setOit(oit);
    passContext.setPeel(peel);
    passContext.setABuffer(aBuffer);
    passContext.setOpaqueDepth(m_opaqueDepth.get());
    passContext.setTransparencyMode(mode);
    {
        MVX_PROFILE_ZONE("frame.record");
        executeRenderGraph(*m_compiled, passContext);
    }
    for (std::uint32_t index : m_renderers.drawOrder())
        m_renderers.at(index)->finishFrame(cb);
    if (aBuffer && (!m_queues.queue(categories::ABufferSurface).empty() || !m_queues.queue(categories::ABufferRanged).empty()))
        aBuffer->scheduleStatsReadback(cb);

    if (target.sampleCount > 1) {
        // Resolve the multisampled image into the single-sampled colour texture.
        const rhi::Color unused = rhi::Color::fromRgbF(0, 0, 0, 0);
        cb->beginPass(target.resolveTarget, unused, {1.0f, 0});
        cb->endPass();
    }

    if (options.readback) {
        rhi::ResourceUpdateBatch* rb = rhi->nextResourceUpdateBatch();
        enqueueTextureReadback(rb, target.color, options.readback);
        cb->resourceUpdate(rb);
    }

    if (!hostCb) {
        if (auto end = m_graphics->endOffscreenFrame(); !end)
            return end.error();
    }

    stats.meshUploads = static_cast<std::uint32_t>(m_meshCache->uploadCount() - uploadsBefore);
    if (m_meshCache->deferredCount() != deferredBefore)
        stats.redrawRequested = true;   // a mesh uploaded by another view is not usable in this frame yet
    if (m_meshCache->pendingCount() != 0)
        stats.redrawRequested = true;   // meshes still being prepared or waiting for upload budget
    if (m_aBuffer && m_aBuffer->statsPending())
        stats.redrawRequested = true;   // the A-buffer statistics land with a later frame
    stats.cpuMilliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return stats;
}

Result<RenderView> Engine::pickView(const SceneRenderData& snapshot, Entity camera, const PickOptions& options)
{
    if (m_gpuReleased)
        return makeError(ErrorCode::NotInitialized, "GPU resources were released; call restoreGpuResources()");
    if (!m_picker.isInitialized()) {
        if (auto r = m_picker.initialize(*m_graphics); !r)
            return r.error();
    }
    auto viewResult = RenderView::fromSnapshot(snapshot, camera, options.viewport.width(), options.viewport.height(),
                                               toMat4(m_graphics->clipSpaceCorrection()));
    if (!viewResult)
        return viewResult.error();
    RenderView view = std::move(viewResult).value();
    view.layerMask = options.layerMask;
    view.clipPlaneCount = static_cast<int>(std::min<std::size_t>(options.clipPlanes.size(), RenderView::kMaxClipPlanes));
    for (int i = 0; i < view.clipPlaneCount; ++i)
        view.clipPlanes[i] = options.clipPlanes[static_cast<std::size_t>(i)];
    return view;
}

Result<std::vector<PickHit>> Engine::pickHits(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                              const PickOptions& options)
{
    if (!snapshot)
        return makeError(ErrorCode::InvalidArgument, "null snapshot");
    auto view = pickView(*snapshot, camera, options);
    if (!view)
        return view.error();

    auto cb = m_graphics->beginOffscreenFrame();
    if (!cb)
        return cb.error();
    m_meshCache->beginFrame(m_frameIndex);
    std::optional<PickAnswer> answer;
    auto recorded = recordPick(m_picker, m_renderers, *m_graphics, *m_meshCache, *snapshot, view.value(), options.pixel,
                               options.query, cb.value(), [&](PickAnswer a) { answer = std::move(a); });
    if (auto end = m_graphics->endOffscreenFrame(); !end)
        return end.error();
    if (!recorded)
        return recorded.error();
    if (!answer || answer->failed)
        return makeError(ErrorCode::Unsupported,
                         answer && !answer->error.empty() ? answer->error : "the pick readback did not complete");
    return std::move(answer->hits);
}

Result<std::optional<PickHit>> Engine::pickPoint(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                                 const PickOptions& options)
{
    auto hits = pickHits(std::move(snapshot), camera, options);
    if (!hits)
        return hits.error();
    if (hits.value().empty())
        return std::optional<PickHit>{};
    return std::optional<PickHit>{std::move(hits.value().front())};
}

Result<std::optional<Entity>> Engine::pick(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                           const PickOptions& options)
{
    auto r = pickPoint(std::move(snapshot), camera, options);
    if (!r)
        return r.error();
    if (!r.value())
        return std::optional<Entity>{};
    return std::optional<Entity>{r.value()->entity};
}

Result<void> Engine::pickHitsHosted(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                    const PickOptions& options, rhi::CommandBuffer* commandBuffer,
                                    std::function<void(PickAnswer)> done)
{
    if (!snapshot)
        return makeError(ErrorCode::InvalidArgument, "null snapshot");
    if (!commandBuffer || !done)
        return makeError(ErrorCode::InvalidArgument, "a hosted pick needs the host's command buffer and a callback");
    auto view = pickView(*snapshot, camera, options);
    if (!view)
        return view.error();
    m_meshCache->beginFrame(m_frameIndex);
    // The snapshot only has to outlive the recording: the pickers copy what their callbacks need.
    return recordPick(m_picker, m_renderers, *m_graphics, *m_meshCache, *snapshot, view.value(), options.pixel,
                      options.query, commandBuffer, std::move(done));
}

Result<void> Engine::pickHosted(std::shared_ptr<const SceneRenderData> snapshot, Entity camera,
                                const PickOptions& options, rhi::CommandBuffer* commandBuffer,
                                MeshPicker::Callback done)
{
    if (!done)
        return makeError(ErrorCode::InvalidArgument, "pickHosted needs a callback");
    return pickHitsHosted(std::move(snapshot), camera, options, commandBuffer, [done = std::move(done)](PickAnswer a) {
        done(a.hits.empty() ? std::nullopt : std::optional<PickHit>(std::move(a.hits.front())));
    });
}

std::uint64_t Engine::pickMemoryBytes() const noexcept
{
    std::uint64_t bytes = m_picker.memoryBytes();
    for (std::size_t i = 0; i < m_renderers.size(); ++i)
        bytes += m_renderers.at(i)->pickMemoryBytes();
    return bytes;
}

void Engine::releaseGpuResources()
{
    if (m_gpuReleased)
        return;
    m_picker.release();
    m_oit.reset();
    m_peel.reset();
    m_aBuffer.reset();
    m_opaqueDepth.reset();
    m_meshCache->releaseAll();
    m_renderers.releaseAll(*m_graphics);
    m_gpuReleased = true;
}

void Engine::restoreGpuResources()
{
    if (!m_gpuReleased)
        return;
    m_renderers.initializeAll(*m_graphics);
    m_gpuReleased = false;
}

} // namespace mvx
