// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/OpaqueDepth.hpp>

#include <mvx/graphics/ShaderLoader.hpp>
#include "ShaderRegistration.hpp"

namespace mvx {

OpaqueDepth::OpaqueDepth(GraphicsContext& graphics) : m_graphics(graphics) {}
OpaqueDepth::~OpaqueDepth() { release(); }

void OpaqueDepth::release()
{
    releaseCopy();
    m_fallbackRt.reset();
    m_fallbackRp.reset();
    m_fallback.reset();
    m_fallbackCleared = false;
}

void OpaqueDepth::releaseCopy()
{
    m_pipeline.reset();
    m_srb.reset();
    m_sampler.reset();
    m_rt.reset();
    m_rpDesc.reset();
    m_texture.reset();
    m_source = nullptr;
    m_failed = false;
}

rhi::Texture* OpaqueDepth::fallback()
{
    if (!m_fallback) {
        rhi::Device* rhi = m_graphics.rhi();
        auto t = adopt(rhi->newTexture(rhi::Texture::R32F, Size(1, 1), 1, rhi::Texture::RenderTarget));
        if (!t->create())
            return nullptr;
        auto rt = adopt(rhi->newTextureRenderTarget(rhi::TextureRenderTargetDescription{rhi::ColorAttachment(t.get())}));
        auto rp = adopt(rt->newCompatibleRenderPassDescriptor());
        rt->setRenderPassDescriptor(rp.get());
        if (!rt->create())
            return nullptr;
        m_fallback = std::move(t);
        m_fallbackRt = std::move(rt);
        m_fallbackRp = std::move(rp);
        m_fallbackCleared = false;
    }
    return m_fallback.get();
}

rhi::Texture* OpaqueDepth::request(Size size, rhi::Texture* depth, int samples)
{
    m_requested = true;
    if (!depth || m_failed)
        return nullptr;
    if (m_texture && m_size == size && m_source == depth && m_samples == samples)
        return m_texture.get();

    rhi::Device* rhi = m_graphics.rhi();
    releaseCopy();
    if (!rhi->isTextureFormatSupported(rhi::Texture::R32F, rhi::Texture::RenderTarget)) {
        m_graphics.log().warning("opaque depth copy unavailable: the device cannot render to R32F; volumes and CSG are "
                                 "not occluded by opaque geometry");
        m_failed = true;
        return nullptr;
    }
    registerRenderingShaders();
    auto vs = loadShader("oit_composite.vert");
    auto fs = loadShader(samples > 1 ? "depth_copy_ms.frag" : "depth_copy.frag");
    if (!vs || !fs) {
        m_graphics.log().error("OpaqueDepth: shaders are missing from the build");
        m_failed = true;
        return nullptr;
    }
    auto tex = adopt(rhi->newTexture(rhi::Texture::R32F, size, 1, rhi::Texture::RenderTarget));
    m_sampler = adopt(rhi->newSampler(rhi::Sampler::Nearest, rhi::Sampler::Nearest, rhi::Sampler::None,
                                      rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
    if (!tex->create() || !m_sampler->create()) {
        m_failed = true;
        return nullptr;
    }
    m_rt = adopt(rhi->newTextureRenderTarget(rhi::TextureRenderTargetDescription{rhi::ColorAttachment(tex.get())}));
    m_rpDesc = adopt(m_rt->newCompatibleRenderPassDescriptor());
    m_rt->setRenderPassDescriptor(m_rpDesc.get());
    if (!m_rt->create()) {
        m_failed = true;
        return nullptr;
    }
    m_srb = adopt(rhi->newShaderResourceBindings());
    m_srb->setBindings({rhi::ShaderResourceBinding::sampledTexture(0, rhi::ShaderResourceBinding::FragmentStage, depth,
                                                                  m_sampler.get())});
    if (!m_srb->create()) {
        m_failed = true;
        return nullptr;
    }
    m_pipeline = adopt(rhi->newGraphicsPipeline());
    m_pipeline->setShaderStages({{rhi::ShaderStage::Vertex, vs.value()}, {rhi::ShaderStage::Fragment, fs.value()}});
    m_pipeline->setVertexInputLayout({});
    m_pipeline->setTopology(rhi::GraphicsPipeline::Triangles);
    m_pipeline->setCullMode(rhi::GraphicsPipeline::None);
    m_pipeline->setDepthTest(false);
    m_pipeline->setDepthWrite(false);
    m_pipeline->setShaderResourceBindings(m_srb.get());
    m_pipeline->setRenderPassDescriptor(m_rpDesc.get());
    if (!m_pipeline->create()) {
        m_graphics.log().error("OpaqueDepth: pipeline creation failed");
        m_failed = true;
        return nullptr;
    }
    m_texture = std::move(tex);
    m_size = size;
    m_samples = samples;
    m_source = depth;
    return m_texture.get();
}

void OpaqueDepth::record(rhi::CommandBuffer* cb)
{
    if (m_requested && m_fallback && !m_fallbackCleared) {
        cb->beginPass(m_fallbackRt.get(), rhi::Color::fromRgbF(1, 0, 0, 0), {1.0f, 0});
        cb->endPass();
        m_fallbackCleared = true;
    }
    if (!m_requested || !m_texture || !m_pipeline)
        return;
    cb->beginPass(m_rt.get(), rhi::Color::fromRgbF(1, 0, 0, 0), {1.0f, 0});
    cb->setViewport({0, 0, float(m_size.width()), float(m_size.height())});
    cb->setScissor({0, 0, m_size.width(), m_size.height()});
    cb->setGraphicsPipeline(m_pipeline.get());
    cb->setShaderResources(m_srb.get());
    cb->draw(3);
    cb->endPass();
}

} // namespace mvx
