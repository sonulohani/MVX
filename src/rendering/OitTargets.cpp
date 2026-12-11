// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/OitTargets.hpp>

#include <mvx/graphics/ShaderLoader.hpp>

namespace mvx {

OitTargets::~OitTargets() = default;

Result<std::unique_ptr<OitTargets>> OitTargets::create(GraphicsContext& gfx, QSize size, QRhiTexture* depth)
{
    QRhi* rhi = gfx.rhi();
    if (!depth || depth->pixelSize() != size || depth->sampleCount() != 1)
        return makeError(ErrorCode::InvalidArgument, "OIT needs a single-sampled depth texture of the view size");
    if (!rhi->isTextureFormatSupported(QRhiTexture::RGBA16F) || !rhi->isTextureFormatSupported(QRhiTexture::R16F))
        return makeError(ErrorCode::Unsupported, "the device lacks RGBA16F/R16F render targets");
    if (gfx.capabilities().maxColorAttachments < 2)
        return makeError(ErrorCode::Unsupported, "the device lacks multiple render targets");
    auto vs = loadShader(":/mvx/shaders/oit_composite.vert.qsb");
    auto fs = loadShader(":/mvx/shaders/oit_composite.frag.qsb");
    if (!vs || !fs)
        return makeError(ErrorCode::ResourceCreationFailed, "OIT composite shaders are missing from the build");

    std::unique_ptr<OitTargets> t(new OitTargets);
    t->m_graphics = &gfx;
    t->m_size = size;
    t->m_depthRaw = depth;
    t->m_vs = vs.value();
    t->m_fs = fs.value();
    t->m_accum = adopt(rhi->newTexture(QRhiTexture::RGBA16F, size, 1, QRhiTexture::RenderTarget));
    t->m_coverage = adopt(rhi->newTexture(QRhiTexture::R16F, size, 1, QRhiTexture::RenderTarget));
    if (!t->m_accum->create() || !t->m_coverage->create())
        return makeError(ErrorCode::ResourceCreationFailed, "OIT target creation failed");

    QRhiTextureRenderTargetDescription desc;
    desc.setColorAttachments({QRhiColorAttachment(t->m_accum.get()), QRhiColorAttachment(t->m_coverage.get())});
    desc.setDepthTexture(depth);
    t->m_rt = adopt(rhi->newTextureRenderTarget(desc, QRhiTextureRenderTarget::PreserveDepthStencilContents));
    t->m_rpDesc = adopt(t->m_rt->newCompatibleRenderPassDescriptor());
    t->m_rt->setRenderPassDescriptor(t->m_rpDesc.get());
    if (!t->m_rt->create())
        return makeError(ErrorCode::ResourceCreationFailed, "OIT render target creation failed");

    t->m_sampler = adopt(rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
                                         QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
    if (!t->m_sampler->create())
        return makeError(ErrorCode::ResourceCreationFailed, "OIT sampler creation failed");
    t->m_srb = adopt(rhi->newShaderResourceBindings());
    t->m_srb->setBindings(
        {QRhiShaderResourceBinding::sampledTexture(0, QRhiShaderResourceBinding::FragmentStage, t->m_accum.get(),
                                                   t->m_sampler.get()),
         QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
                                                   t->m_coverage.get(), t->m_sampler.get())});
    if (!t->m_srb->create())
        return makeError(ErrorCode::ResourceCreationFailed, "OIT bindings creation failed");
    return t;
}

void OitTargets::composite(QRhiCommandBuffer* cb, QRhiRenderPassDescriptor* rp, QSize)
{
    if (!m_pipeline || m_pipelineRp != rp) {
        auto p = adopt(m_graphics->rhi()->newGraphicsPipeline());
        p->setShaderStages({{QRhiShaderStage::Vertex, m_vs}, {QRhiShaderStage::Fragment, m_fs}});
        p->setVertexInputLayout({});
        p->setTopology(QRhiGraphicsPipeline::Triangles);
        p->setCullMode(QRhiGraphicsPipeline::None);
        p->setDepthTest(false);
        p->setDepthWrite(false);
        QRhiGraphicsPipeline::TargetBlend blend;
        blend.enable = true;
        blend.srcColor = QRhiGraphicsPipeline::SrcAlpha;
        blend.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
        blend.srcAlpha = QRhiGraphicsPipeline::Zero;
        blend.dstAlpha = QRhiGraphicsPipeline::One;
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
