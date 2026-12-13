// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/PeelTargets.hpp>

#include <mvx/graphics/ShaderLoader.hpp>
#include "ShaderRegistration.hpp"

namespace mvx {

PeelTargets::~PeelTargets() = default;

Result<std::unique_ptr<PeelTargets>> PeelTargets::create(GraphicsContext& gfx, Size size, rhi::Texture* opaqueDepth,
                                                         int layers)
{
    if (layers < 1 || layers > kMaxLayers)
        return makeError(ErrorCode::InvalidArgument, "depth peeling supports 1 to 8 layers");
    if (!opaqueDepth || opaqueDepth->pixelSize() != size || opaqueDepth->sampleCount() != 1 ||
        opaqueDepth->format() != rhi::Texture::D32F)
        return makeError(ErrorCode::InvalidArgument,
                         "depth peeling needs a single-sampled D32F depth texture of the view size");
    registerRenderingShaders();
    auto vs = loadShader("oit_composite.vert");
    auto fs = loadShader("peel_composite.frag");
    if (!vs || !fs)
        return makeError(ErrorCode::ResourceCreationFailed, "depth peeling shaders are missing from the build");

    rhi::Device* rhi = gfx.rhi();
    std::unique_ptr<PeelTargets> t(new PeelTargets);
    t->m_graphics = &gfx;
    t->m_size = size;
    t->m_opaqueDepth = opaqueDepth;
    t->m_vs = vs.value();
    t->m_fs = fs.value();
    t->m_depth.resize(static_cast<std::size_t>(layers));
    for (auto& d : t->m_depth) {
        d = adopt(rhi->newTexture(rhi::Texture::D32F, size, 1, rhi::Texture::RenderTarget));
        if (!d->create())
            return makeError(ErrorCode::ResourceCreationFailed, "peel depth texture creation failed");
    }
    t->m_sampler = adopt(rhi->newSampler(rhi::Sampler::Nearest, rhi::Sampler::Nearest, rhi::Sampler::None,
                                         rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
    if (!t->m_sampler->create())
        return makeError(ErrorCode::ResourceCreationFailed, "peel sampler creation failed");

    t->m_layers.resize(static_cast<std::size_t>(layers));
    for (int i = 0; i < layers; ++i) {
        Layer& l = t->m_layers[static_cast<std::size_t>(i)];
        l.color = adopt(rhi->newTexture(rhi::Texture::RGBA8, size, 1, rhi::Texture::RenderTarget));
        if (!l.color->create())
            return makeError(ErrorCode::ResourceCreationFailed, "peel layer creation failed");
        rhi::TextureRenderTargetDescription desc{rhi::ColorAttachment(l.color.get())};
        desc.setDepthTexture(t->m_depth[static_cast<std::size_t>(i)].get());
        l.rt = adopt(rhi->newTextureRenderTarget(desc));
        if (i == 0) {
            t->m_rpDesc = adopt(l.rt->newCompatibleRenderPassDescriptor());
        }
        l.rt->setRenderPassDescriptor(t->m_rpDesc.get());
        if (!l.rt->create())
            return makeError(ErrorCode::ResourceCreationFailed, "peel render target creation failed");
        l.srb = adopt(rhi->newShaderResourceBindings());
        l.srb->setBindings({rhi::ShaderResourceBinding::sampledTexture(0, rhi::ShaderResourceBinding::FragmentStage,
                                                                      l.color.get(), t->m_sampler.get())});
        if (!l.srb->create())
            return makeError(ErrorCode::ResourceCreationFailed, "peel bindings creation failed");
    }
    return t;
}

void PeelTargets::composite(rhi::CommandBuffer* cb, rhi::RenderPassDescriptor* rp, int layer)
{
    if (!m_pipeline || m_pipelineRp != rp) {
        auto p = adopt(m_graphics->rhi()->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, m_vs}, {rhi::ShaderStage::Fragment, m_fs}});
        p->setVertexInputLayout({});
        p->setTopology(rhi::GraphicsPipeline::Triangles);
        p->setCullMode(rhi::GraphicsPipeline::None);
        p->setDepthTest(false);
        p->setDepthWrite(false);
        rhi::GraphicsPipeline::TargetBlend blend; // premultiplied alpha
        blend.enable = true;
        blend.srcColor = blend.srcAlpha = rhi::GraphicsPipeline::One;
        blend.dstColor = blend.dstAlpha = rhi::GraphicsPipeline::OneMinusSrcAlpha;
        p->setTargetBlends({blend});
        p->setShaderResourceBindings(m_layers.front().srb.get());
        p->setRenderPassDescriptor(rp);
        if (!p->create()) {
            m_graphics->log().error("depth peeling composite pipeline creation failed");
            return;
        }
        m_pipeline = std::move(p);
        m_pipelineRp = rp;
    }
    cb->setGraphicsPipeline(m_pipeline.get());
    cb->setShaderResources(m_layers[static_cast<std::size_t>(layer)].srb.get());
    cb->draw(3);
}

} // namespace mvx
