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

RenderGraph makeDefaultRenderGraph()
{
    RenderGraph g;
    g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
    g.addPass<TransparentPass>(g.viewColor(), g.viewDepth());
    return g;
}

} // namespace mvx
