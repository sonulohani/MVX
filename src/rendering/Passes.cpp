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
    ctx.recordOpaqueDepth();
    auto scope = ctx.beginRenderPass(m_color, m_depth, LoadOp::Load);
    ctx.drawQueueInterleaved(categories::Transparent);
    if (ctx.transparencyMode() == TransparencyMode::Sorted)
        ctx.drawQueueInterleaved(categories::Annotation);
}

void OitAccumulatePass::execute(RenderPassContext& ctx)
{
    OitTargets* oit = ctx.oit();
    if (!oit)
        return;
    ctx.recordOpaqueDepth();
    rhi::CommandBuffer* cb = ctx.commandBuffer();
    cb->beginPass(oit->renderTarget(), rhi::Color::fromRgbF(0, 0, 0, 0), {1.0f, 0});
    cb->setViewport({0, 0, float(ctx.targetSize().width()), float(ctx.targetSize().height())});
    cb->setScissor({0, 0, ctx.targetSize().width(), ctx.targetSize().height()});
    ctx.drawQueueInterleaved(categories::OitTransparent);
    cb->endPass();
}

void OitCompositePass::execute(RenderPassContext& ctx)
{
    OitTargets* oit = ctx.oit();
    if (!oit)
        return;
    auto scope = ctx.beginRenderPass(m_color, m_depth, LoadOp::Load);
    oit->composite(ctx.commandBuffer(), ctx.target().renderPassDescriptor, ctx.targetSize());
    ctx.drawQueueInterleaved(categories::Annotation);
}

void DepthPeelPass::execute(RenderPassContext& ctx)
{
    PeelTargets* peel = ctx.peel();
    if (!peel)
        return;
    const bool meshes = !ctx.queueEmpty(categories::Peeled);
    const bool slabs = !ctx.queueEmpty(categories::Slab);
    if (!meshes && !slabs && ctx.queueEmpty(categories::Annotation))
        return;
    rhi::CommandBuffer* cb = ctx.commandBuffer();
    const Size size = ctx.targetSize();
    const int layers = meshes ? peel->layers() : 0;
    ctx.recordOpaqueDepth();
    for (int layer = 0; layer < layers; ++layer) {
        cb->beginPass(peel->renderTarget(layer), rhi::Color::fromRgbF(0, 0, 0, 0), {1.0f, 0});
        cb->setViewport({0, 0, float(size.width()), float(size.height())});
        cb->setScissor({0, 0, size.width(), size.height()});
        ctx.setPeelLayer(layer);
        ctx.drawQueue(categories::Peeled);
        cb->endPass();
    }
    ctx.setPeelLayer(-1);
    auto scope = ctx.beginRenderPass(m_color, m_depth, LoadOp::Load);
    // Back to front. Slab i lies between layer i-1 (its depth is the near bound) and layer i (the far bound); slab 0
    // starts at the camera and slab `layers` runs to the opaque depth.
    TranslucentRange range = ctx.translucentRange();
    for (int i = layers; i >= 0; --i) {
        if (slabs) {
            range.nearDepth = i > 0 ? peel->depthTexture(i - 1) : nullptr;
            range.farDepth = i < layers ? peel->depthTexture(i) : nullptr;
            range.last = i == 0;
            const TranslucentRange saved = ctx.translucentRange();
            ctx.translucentRange() = range;
            ctx.drawQueueInterleaved(categories::Slab);
            ctx.translucentRange() = saved;
        }
        if (i > 0)
            peel->composite(cb, ctx.target().renderPassDescriptor, i - 1);
    }
    ctx.drawQueueInterleaved(categories::Annotation);
}

void ABufferCollectPass::execute(RenderPassContext& ctx)
{
    if (!ctx.aBuffer())
        return;
    const bool surfaces = !ctx.queueEmpty(categories::ABufferSurface);
    const bool ranged = !ctx.queueEmpty(categories::ABufferRanged);
    if (!surfaces && !ranged)
        return;
    ctx.recordOpaqueDepth();
    if (surfaces) {
        auto scope = ctx.beginRenderPass(m_color, m_depth, LoadOp::Load);
        ctx.drawQueue(categories::ABufferSurface);
    }
    // A new render pass: the surface lists are complete (and visible) before any contributor reads them.
    if (ranged) {
        auto scope = ctx.beginRenderPass(m_color, m_depth, LoadOp::Load);
        ctx.drawQueueInterleaved(categories::ABufferRanged);
    }
}

void ABufferResolvePass::execute(RenderPassContext& ctx)
{
    ABufferTargets* ab = ctx.aBuffer();
    if (!ab)
        return;
    const bool fragments = !ctx.queueEmpty(categories::ABufferSurface) || !ctx.queueEmpty(categories::ABufferRanged);
    if (!fragments && ctx.queueEmpty(categories::Annotation))
        return;
    auto scope = ctx.beginRenderPass(m_color, m_depth, LoadOp::Load);
    if (fragments)
        ab->resolve(ctx.commandBuffer(), ctx.target().renderPassDescriptor, ctx.target().sampleCount);
    ctx.drawQueueInterleaved(categories::Annotation);
}

namespace {
void addABufferPasses(RenderGraph& g)
{
    g.addPass<ABufferCollectPass>(g.viewColor(), g.viewDepth());
    const PassId collect = g.lastPassId();
    g.addPass<ABufferResolvePass>(g.viewColor(), g.viewDepth());
    g.addOrderConstraint(collect, g.lastPassId());
}
} // namespace

void addTranslucentPasses(RenderGraph& g, TransparencyMode mode)
{
    g.addPass<TransparentPass>(g.viewColor(), g.viewDepth());
    if (mode == TransparencyMode::WeightedBlended) {
        g.addPass<OitAccumulatePass>(g.viewDepth());
        const PassId accumulate = g.lastPassId();
        g.addPass<OitCompositePass>(g.viewColor(), g.viewDepth());
        g.addOrderConstraint(accumulate, g.lastPassId());
    } else if (mode == TransparencyMode::DepthPeeling) {
        g.addPass<DepthPeelPass>(g.viewColor(), g.viewDepth());
    } else if (mode == TransparencyMode::ABuffer) {
        addABufferPasses(g);
    }
}

void addTranslucentPassesForAllModes(RenderGraph& g)
{
    g.addPass<TransparentPass>(g.viewColor(), g.viewDepth());
    g.addPass<OitAccumulatePass>(g.viewDepth());
    const PassId accumulate = g.lastPassId();
    g.addPass<OitCompositePass>(g.viewColor(), g.viewDepth());
    g.addOrderConstraint(accumulate, g.lastPassId());
    g.addPass<DepthPeelPass>(g.viewColor(), g.viewDepth());
    addABufferPasses(g);
}

RenderGraph makeABufferRenderGraph()
{
    RenderGraph g;
    g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
    addTranslucentPasses(g, TransparencyMode::ABuffer);
    return g;
}

RenderGraph makeDepthPeelingRenderGraph()
{
    RenderGraph g;
    g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
    addTranslucentPasses(g, TransparencyMode::DepthPeeling);
    return g;
}

RenderGraph makeWeightedBlendedRenderGraph()
{
    RenderGraph g;
    g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
    addTranslucentPasses(g, TransparencyMode::WeightedBlended);
    return g;
}

RenderGraph makeDefaultRenderGraph()
{
    RenderGraph g;
    g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
    addTranslucentPasses(g, TransparencyMode::Sorted);
    return g;
}

} // namespace mvx
