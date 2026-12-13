// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/Passes.hpp>

namespace mvx {

void OpaquePass::execute(RenderPassContext& ctx)
{
    auto scope = ctx.beginRenderPass(m_color, m_depth, LoadOp::Clear);
    ctx.drawQueue(categories::Opaque);
}

void TransparentPass::execute(RenderPassContext& ctx)
{
    auto scope = ctx.beginRenderPass(m_color, m_depth, LoadOp::Load);
    ctx.drawQueue(categories::Transparent);
}

void OitAccumulatePass::execute(RenderPassContext& ctx)
{
    OitTargets* oit = ctx.oit();
    if (!oit)
        return;
    rhi::CommandBuffer* cb = ctx.commandBuffer();
    cb->beginPass(oit->renderTarget(), rhi::Color::fromRgbF(0, 0, 0, 0), {1.0f, 0});
    cb->setViewport({0, 0, float(ctx.targetSize().width()), float(ctx.targetSize().height())});
    cb->setScissor({0, 0, ctx.targetSize().width(), ctx.targetSize().height()});
    ctx.drawQueue(categories::OitTransparent);
    cb->endPass();
}

void OitCompositePass::execute(RenderPassContext& ctx)
{
    OitTargets* oit = ctx.oit();
    if (!oit)
        return;
    auto scope = ctx.beginRenderPass(m_color, m_depth, LoadOp::Load);
    oit->composite(ctx.commandBuffer(), ctx.target().renderPassDescriptor, ctx.targetSize());
}

void DepthPeelPass::execute(RenderPassContext& ctx)
{
    PeelTargets* peel = ctx.peel();
    if (!peel || ctx.queueEmpty(categories::Peeled))
        return;
    rhi::CommandBuffer* cb = ctx.commandBuffer();
    const Size size = ctx.targetSize();
    for (int layer = 0; layer < peel->layers(); ++layer) {
        cb->beginPass(peel->renderTarget(layer), rhi::Color::fromRgbF(0, 0, 0, 0), {1.0f, 0});
        cb->setViewport({0, 0, float(size.width()), float(size.height())});
        cb->setScissor({0, 0, size.width(), size.height()});
        ctx.setPeelLayer(layer);
        ctx.drawQueue(categories::Peeled);
        cb->endPass();
    }
    ctx.setPeelLayer(-1);
    auto scope = ctx.beginRenderPass(m_color, m_depth, LoadOp::Load);
    for (int layer = peel->layers() - 1; layer >= 0; --layer)
        peel->composite(cb, ctx.target().renderPassDescriptor, layer);
}

RenderGraph makeDepthPeelingRenderGraph()
{
    RenderGraph g;
    g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
    g.addPass<TransparentPass>(g.viewColor(), g.viewDepth());
    g.addPass<DepthPeelPass>(g.viewColor(), g.viewDepth());
    return g;
}

RenderGraph makeWeightedBlendedRenderGraph()
{
    RenderGraph g;
    g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
    g.addPass<TransparentPass>(g.viewColor(), g.viewDepth());
    g.addPass<OitAccumulatePass>(g.viewDepth());
    const PassId accumulate = g.lastPassId();
    g.addPass<OitCompositePass>(g.viewColor(), g.viewDepth());
    g.addOrderConstraint(accumulate, g.lastPassId());
    return g;
}

RenderGraph makeDefaultRenderGraph()
{
    RenderGraph g;
    g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
    g.addPass<TransparentPass>(g.viewColor(), g.viewDepth());
    return g;
}

} // namespace mvx
