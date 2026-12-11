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

RenderGraph makeDefaultRenderGraph()
{
    RenderGraph g;
    g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
    g.addPass<TransparentPass>(g.viewColor(), g.viewDepth());
    return g;
}

} // namespace mvx
