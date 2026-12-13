// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/RenderPassContext.hpp>

namespace mvx {

rhi::Texture* RenderPassContext::texture(ResourceId id) const
{
    if (id == m_viewColor)
        return m_target.color;
    const auto it = m_bound.find(id.value);
    return it == m_bound.end() ? nullptr : it->second;
}

RenderPassScope RenderPassContext::beginRenderPass(ResourceId color, ResourceId depth, LoadOp load)
{
    if (!isViewTarget(color, depth)) {
        // Transient attachments are validated and lifetime-analysed by the graph
        // but not allocated yet (see docs/implementation_roadmap.md).
        m_graphics.log().error("beginRenderPass: only the view colour/depth attachments are supported");
        return RenderPassScope(nullptr);
    }
    rhi::TextureRenderTarget* rt = load == LoadOp::Clear ? m_target.clearTarget : m_target.loadTarget;
    const rhi::Color clear = rhi::Color::fromRgbF(m_view.clearColor.x, m_view.clearColor.y, m_view.clearColor.z,
                                          m_view.clearColor.w);
    m_cb->beginPass(rt, clear, {1.0f, 0});
    m_cb->setViewport({0, 0, float(m_target.size.width()), float(m_target.size.height())});
    m_cb->setScissor({0, 0, m_target.size.width(), m_target.size.height()});
    return RenderPassScope(m_cb);
}

void RenderPassContext::drawQueue(RenderCategory category)
{
    const RenderQueue& queue = m_queues.queue(category);
    if (queue.empty())
        return;
    for (std::uint32_t index : m_renderers.drawOrder()) {
        const RenderQueue slice = queue.forRenderer(index);
        if (slice.empty())
            continue;
        RenderContext rc(m_graphics, m_cb, m_view, m_target.renderPassDescriptor, m_stats, m_peel, m_peelLayer);
        m_renderers.at(index)->render(rc, slice);
    }
}

void executeRenderGraph(const CompiledRenderGraph& graph, RenderPassContext& context)
{
    for (PassId id : graph.order()) {
        IRenderPass* pass = graph.pass(id);
        if (!pass->isEnabled(context.frame())) {
            ++context.stats().passesSkipped;
            continue;
        }
        pass->execute(context);
        ++context.stats().passesExecuted;
    }
}

} // namespace mvx
