// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <unordered_map>
#include <utility>

#include <mvx/rendering/RenderGraph.hpp>
#include <mvx/rendering/ABufferTargets.hpp>
#include <mvx/rendering/OitTargets.hpp>
#include <mvx/rendering/OpaqueDepth.hpp>
#include <mvx/rendering/PeelTargets.hpp>
#include <mvx/rendering/Renderer.hpp>

namespace mvx {

/// RAII handle for an active QRhi render pass; ends the pass on destruction.
class RenderPassScope {
public:
    RenderPassScope(rhi::CommandBuffer* cb) : m_cb(cb) {}
    RenderPassScope(const RenderPassScope&) = delete;
    RenderPassScope& operator=(const RenderPassScope&) = delete;
    RenderPassScope(RenderPassScope&& o) noexcept : m_cb(std::exchange(o.m_cb, nullptr)) {}
    ~RenderPassScope() { end(); }
    void end()
    {
        if (m_cb)
            m_cb->endPass();
        m_cb = nullptr;
    }

private:
    rhi::CommandBuffer* m_cb;
};

/// Execution-time services for IRenderPass::execute().
class MVX_RENDERING_EXPORT RenderPassContext {
public:
    RenderPassContext(GraphicsContext& graphics, rhi::CommandBuffer* cb, const RenderView& view,
                      const RenderTargetInfo& target, RendererRegistry& renderers, RenderQueueSet& queues,
                      const RenderScene& scene, const FrameInfo& frame, FrameStats& stats, ResourceId viewColor,
                      ResourceId viewDepth)
        : m_graphics(graphics), m_cb(cb), m_view(view), m_target(target), m_renderers(renderers), m_queues(queues),
          m_scene(scene), m_frame(frame), m_stats(stats), m_viewColor(viewColor), m_viewDepth(viewDepth)
    {
    }

    [[nodiscard]] GraphicsContext& graphics() const noexcept { return m_graphics; }
    [[nodiscard]] rhi::Device* rhi() const noexcept { return m_graphics.rhi(); }
    [[nodiscard]] rhi::CommandBuffer* commandBuffer() const noexcept { return m_cb; }
    [[nodiscard]] const RenderView& view() const noexcept { return m_view; }
    [[nodiscard]] const RenderScene& scene() const noexcept { return m_scene; }
    [[nodiscard]] const FrameInfo& frame() const noexcept { return m_frame; }
    [[nodiscard]] FrameStats& stats() const noexcept { return m_stats; }
    [[nodiscard]] Size targetSize() const noexcept { return m_target.size; }
    /// Weighted blended OIT state, or nullptr when OIT is not active for this frame.
    [[nodiscard]] OitTargets* oit() const noexcept { return m_oit; }
    void setOit(OitTargets* oit) noexcept { m_oit = oit; }
    /// Depth peeling state, or nullptr when it is not active for this frame.
    [[nodiscard]] PeelTargets* peel() const noexcept { return m_peel; }
    void setPeel(PeelTargets* peel) noexcept { m_peel = peel; }
    /// A-buffer state, or nullptr when TransparencyMode::ABuffer is not active for this frame. Also handed to
    /// renderers through translucentRange().aBuffer.
    [[nodiscard]] ABufferTargets* aBuffer() const noexcept { return m_range.aBuffer; }
    void setABuffer(ABufferTargets* aBuffer) noexcept { m_range.aBuffer = aBuffer; }
    /// Layer reported to renderers by drawQueue() (-1 outside peeling).
    void setPeelLayer(int layer) noexcept { m_peelLayer = layer; }
    /// Copy of the opaque depth (OpaqueDepth), or nullptr when no renderer asked for it this frame.
    [[nodiscard]] OpaqueDepth* opaqueDepth() const noexcept { return m_opaqueDepth; }
    void setOpaqueDepth(OpaqueDepth* depth) noexcept { m_opaqueDepth = depth; }
    /// Records the opaque depth copy if a renderer asked for it and it was not recorded yet this frame. Call it
    /// outside a render pass, before the first pass that draws translucent queues (the built-in ones do). Also
    /// points translucentRange().opaqueDepth at the copy.
    void recordOpaqueDepth();
    /// The depth interval handed to renderers by drawQueue()/drawQueueInterleaved() (RenderContext::translucentRange()).
    [[nodiscard]] TranslucentRange& translucentRange() noexcept { return m_range; }
    [[nodiscard]] TransparencyMode transparencyMode() const noexcept { return m_mode; }
    void setTransparencyMode(TransparencyMode mode) noexcept { m_mode = mode; }
    /// The registered renderer with this id (passes that cooperate with one renderer), or nullptr.
    [[nodiscard]] IRenderer* findRenderer(RendererId id) const { return m_renderers.find(id); }
    [[nodiscard]] bool queueEmpty(RenderCategory category) const { return m_queues.queue(category).empty(); }
    [[nodiscard]] rhi::CommandBuffer* cb() const noexcept { return m_cb; }
    [[nodiscard]] const RenderTargetInfo& target() const noexcept { return m_target; }

    /// Texture bound to an imported resource for this frame (nullptr if unbound).
    [[nodiscard]] rhi::Texture* texture(ResourceId id) const;
    void bindImported(ResourceId id, rhi::Texture* texture) { m_bound[id.value] = texture; }

    /// Begins a render pass into the view's colour/depth attachments.
    /// Clear: clears to the view clear colour and depth 1. Load: preserves contents.
    /// Other attachment combinations (transients) are not supported yet and
    /// return a scope that must not be drawn into (checked with isViewTarget()).
    [[nodiscard]] RenderPassScope beginRenderPass(ResourceId color, ResourceId depth, LoadOp load);
    [[nodiscard]] bool isViewTarget(ResourceId color, ResourceId depth) const noexcept
    {
        return color == m_viewColor && (!depth.isValid() || depth == m_viewDepth);
    }

    /// Invokes every renderer that submitted entries to `category`, in renderer
    /// draw order, each with its own slice of the sorted queue.
    void drawQueue(RenderCategory category);
    /// Like drawQueue(), but in global sort-key order: consecutive entries of the same renderer form one
    /// IRenderer::render() call, so objects of different renderers (meshes, volumes, CSG) interleave by depth.
    void drawQueueInterleaved(RenderCategory category);

private:
    GraphicsContext& m_graphics;
    rhi::CommandBuffer* m_cb;
    const RenderView& m_view;
    const RenderTargetInfo& m_target;
    RendererRegistry& m_renderers;
    RenderQueueSet& m_queues;
    const RenderScene& m_scene;
    const FrameInfo& m_frame;
    FrameStats& m_stats;
    ResourceId m_viewColor, m_viewDepth;
    std::unordered_map<std::uint32_t, rhi::Texture*> m_bound;
    OitTargets* m_oit = nullptr;
    PeelTargets* m_peel = nullptr;
    int m_peelLayer = -1;
    OpaqueDepth* m_opaqueDepth = nullptr;
    TranslucentRange m_range;
    TransparencyMode m_mode = TransparencyMode::Sorted;
    bool m_depthRecorded = false;
};

/// Executes the passes of a compiled graph in order, skipping disabled ones.
MVX_RENDERING_EXPORT void executeRenderGraph(const CompiledRenderGraph& graph, RenderPassContext& context);

} // namespace mvx
