// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/OitTargets.hpp>

#include <mvx/graphics/ShaderLoader.hpp>
#include "ShaderRegistration.hpp"

namespace mvx {

OitTargets::~OitTargets() = default;

Result<std::unique_ptr<OitTargets>> OitTargets::create(GraphicsContext& gfx, Size size, rhi::Texture* depth)
{
    rhi::Device* rhi = gfx.rhi();
    if (!depth || depth->pixelSize() != size || depth->sampleCount() != 1)
        return makeError(ErrorCode::InvalidArgument, "OIT needs a single-sampled depth texture of the view size");
    if (!rhi->isTextureFormatSupported(rhi::Texture::RGBA16F) || !rhi->isTextureFormatSupported(rhi::Texture::R16F))
        return makeError(ErrorCode::Unsupported, "the device lacks RGBA16F/R16F render targets");
    if (gfx.capabilities().maxColorAttachments < 2)
        return makeError(ErrorCode::Unsupported, "the device lacks multiple render targets");
    registerRenderingShaders();
    auto vs = loadShader("oit_composite.vert");
    auto fs = loadShader("oit_composite.frag");
    if (!vs || !fs)
        return makeError(ErrorCode::ResourceCreationFailed, "OIT composite shaders are missing from the build");

    std::unique_ptr<OitTargets> t(new OitTargets);
    t->m_graphics = &gfx;
    t->m_size = size;
    t->m_depthRaw = depth;
    t->m_vs = vs.value();
    t->m_fs = fs.value();
    t->m_accum = adopt(rhi->newTexture(rhi::Texture::RGBA16F, size, 1, rhi::Texture::RenderTarget));
    t->m_coverage = adopt(rhi->newTexture(rhi::Texture::R16F, size, 1, rhi::Texture::RenderTarget));
    if (!t->m_accum->create() || !t->m_coverage->create())
        return makeError(ErrorCode::ResourceCreationFailed, "OIT target creation failed");

    rhi::TextureRenderTargetDescription desc;
    desc.setColorAttachments({rhi::ColorAttachment(t->m_accum.get()), rhi::ColorAttachment(t->m_coverage.get())});
    desc.setDepthTexture(depth);
    t->m_rt = adopt(rhi->newTextureRenderTarget(desc, rhi::TextureRenderTarget::PreserveDepthStencilContents));
    t->m_rpDesc = adopt(t->m_rt->newCompatibleRenderPassDescriptor());
    t->m_rt->setRenderPassDescriptor(t->m_rpDesc.get());
    if (!t->m_rt->create())
        return makeError(ErrorCode::ResourceCreationFailed, "OIT render target creation failed");

    t->m_sampler = adopt(rhi->newSampler(rhi::Sampler::Nearest, rhi::Sampler::Nearest, rhi::Sampler::None,
                                         rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
    if (!t->m_sampler->create())
        return makeError(ErrorCode::ResourceCreationFailed, "OIT sampler creation failed");
    t->m_srb = adopt(rhi->newShaderResourceBindings());
    t->m_srb->setBindings(
        {rhi::ShaderResourceBinding::sampledTexture(0, rhi::ShaderResourceBinding::FragmentStage, t->m_accum.get(),
                                                   t->m_sampler.get()),
         rhi::ShaderResourceBinding::sampledTexture(1, rhi::ShaderResourceBinding::FragmentStage,
                                                   t->m_coverage.get(), t->m_sampler.get())});
    if (!t->m_srb->create())
        return makeError(ErrorCode::ResourceCreationFailed, "OIT bindings creation failed");
    return t;
}

void OitTargets::composite(rhi::CommandBuffer* cb, rhi::RenderPassDescriptor* rp, Size)
{
    if (!m_pipeline || m_pipelineRp != rp) {
        auto p = adopt(m_graphics->rhi()->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, m_vs}, {rhi::ShaderStage::Fragment, m_fs}});
        p->setVertexInputLayout({});
        p->setTopology(rhi::GraphicsPipeline::Triangles);
        p->setCullMode(rhi::GraphicsPipeline::None);
        p->setDepthTest(false);
        p->setDepthWrite(false);
        rhi::GraphicsPipeline::TargetBlend blend;
        blend.enable = true;
        blend.srcColor = rhi::GraphicsPipeline::SrcAlpha;
        blend.dstColor = rhi::GraphicsPipeline::OneMinusSrcAlpha;
        blend.srcAlpha = rhi::GraphicsPipeline::Zero;
        blend.dstAlpha = rhi::GraphicsPipeline::One;
        p->setTargetBlends({blend});
        p->setShaderResourceBindings(m_srb.get());
        p->setRenderPassDescriptor(rp);
        if (!p->create()) {
            m_graphics->log().error("OIT composite pipeline creation failed");
            return;
        }
        m_pipeline = std::move(p);
        m_pipelineRp = rp;
    }
    // viewport and scissor come from the active pass (RenderPassContext::beginRenderPass)
    cb->setGraphicsPipeline(m_pipeline.get());
    cb->setShaderResources(m_srb.get());
    cb->draw(3);
}

} // namespace mvx
