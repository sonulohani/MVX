// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "Consumer.hpp"

#include <cstring>

#include <mvx/graphics/ShaderLoader.hpp>

#include <mvx/detail/shaders_consumer.hpp>

namespace consumer {

namespace {
struct ViewUbo {
    float viewProj[16];
    float right[4];
    float up[4];
};
struct ItemUbo {
    float centerSize[4];
    float color[4];
};
} // namespace

struct LandmarkRenderer::Impl {
    mvx::rhi::Shader vs, fs;
    mvx::RhiPtr<mvx::rhi::Buffer> viewUbo, itemUbo;
    mvx::RhiPtr<mvx::rhi::ShaderResourceBindings> srb;
    mvx::RhiPtr<mvx::rhi::GraphicsPipeline> pipeline;
    mvx::rhi::RenderPassDescriptor* pipelineRp = nullptr;
    std::uint32_t stride = 0;
    std::uint32_t capacity = 0;
    std::uint32_t drawCount = 0;
    bool ready = false;

    bool rebuild(mvx::rhi::Device* rhi, std::uint32_t cap)
    {
        itemUbo = mvx::adopt(rhi->newBuffer(mvx::rhi::Buffer::Dynamic, mvx::rhi::Buffer::UniformBuffer, stride * cap));
        if (!itemUbo->create())
            return false;
        capacity = cap;
        const auto stages = mvx::rhi::ShaderResourceBinding::VertexStage | mvx::rhi::ShaderResourceBinding::FragmentStage;
        srb->setBindings({mvx::rhi::ShaderResourceBinding::uniformBuffer(0, stages, viewUbo.get()),
                          mvx::rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(1, stages, itemUbo.get(),
                                                                                    sizeof(ItemUbo))});
        return srb->create();
    }
};

LandmarkRenderer::LandmarkRenderer() : d(std::make_unique<Impl>()) {}
LandmarkRenderer::~LandmarkRenderer() = default;

void LandmarkRenderer::initialize(mvx::GraphicsContext& gfx)
{
    mvx::detail::registerShaders_consumer();
    auto vs = mvx::loadShader("landmark.vert");
    auto fs = mvx::loadShader("landmark.frag");
    if (!vs || !fs) {
        gfx.log().error("landmark shaders missing");
        return;
    }
    d->vs = vs.value();
    d->fs = fs.value();
    mvx::rhi::Device* rhi = gfx.rhi();
    d->stride = static_cast<std::uint32_t>((sizeof(ItemUbo) + rhi->ubufAlignment() - 1) / rhi->ubufAlignment() *
                                     rhi->ubufAlignment());
    d->viewUbo = mvx::adopt(rhi->newBuffer(mvx::rhi::Buffer::Dynamic, mvx::rhi::Buffer::UniformBuffer, sizeof(ViewUbo)));
    d->ready = d->viewUbo->create();
    d->srb = mvx::adopt(rhi->newShaderResourceBindings());
    d->ready = d->ready && d->rebuild(rhi, 16);
}

void LandmarkRenderer::releaseResources(mvx::GraphicsContext&)
{
    d->pipeline.reset();
    d->srb.reset();
    d->viewUbo.reset();
    d->itemUbo.reset();
    d->pipelineRp = nullptr;
    d->ready = false;
}

void LandmarkRenderer::prepare(const mvx::RenderScene& scene, mvx::FramePrepareContext& ctx)
{
    d->drawCount = 0;
    const auto& items = scene.items<LandmarkItem>();
    if (!d->ready || items.empty())
        return;
    mvx::rhi::Device* rhi = ctx.graphics().rhi();
    if (items.size() > d->capacity && !d->rebuild(rhi, static_cast<std::uint32_t>(items.size() * 2)))
        return;

    if (!d->pipeline || d->pipelineRp != ctx.renderPassDescriptor()) {
        auto p = mvx::adopt(rhi->newGraphicsPipeline());
        p->setShaderStages({{mvx::rhi::ShaderStage::Vertex, d->vs}, {mvx::rhi::ShaderStage::Fragment, d->fs}});
        p->setVertexInputLayout({});
        p->setSampleCount(ctx.sampleCount());
        p->setTopology(mvx::rhi::GraphicsPipeline::TriangleStrip);
        p->setCullMode(mvx::rhi::GraphicsPipeline::None);
        p->setDepthTest(true);
        p->setDepthWrite(false);
        p->setDepthOp(mvx::rhi::GraphicsPipeline::LessOrEqual);
        p->setShaderResourceBindings(d->srb.get());
        p->setRenderPassDescriptor(ctx.renderPassDescriptor());
        if (!p->create()) {
            ctx.log().error("landmark pipeline creation failed");
            return;
        }
        d->pipeline = std::move(p);
        d->pipelineRp = ctx.renderPassDescriptor();
    }

    const auto& v = ctx.view();
    ViewUbo vu{};
    std::memcpy(vu.viewProj, v.viewProjection.m.data(), sizeof(vu.viewProj));
    for (int i = 0; i < 3; ++i) { // camera right/up in world space = rows of the view matrix
        vu.right[i] = static_cast<float>(v.viewMatrix.at(0, i));
        vu.up[i] = static_cast<float>(v.viewMatrix.at(1, i));
    }
    ctx.updates()->updateDynamicBuffer(d->viewUbo.get(), 0, sizeof(ViewUbo), &vu);

    for (const auto& item : items) {
        ItemUbo iu{{item.position.x, item.position.y, item.position.z, item.radius},
                   {item.color.x, item.color.y, item.color.z, item.color.w}};
        ctx.updates()->updateDynamicBuffer(d->itemUbo.get(), d->drawCount * d->stride, sizeof(ItemUbo), &iu);
        ctx.submit(mvx::categories::Overlay, d->drawCount, d->drawCount);
        ++d->drawCount;
    }
}

void LandmarkRenderer::render(mvx::RenderContext& ctx, const mvx::RenderQueue& queue)
{
    if (!d->pipeline)
        return;
    mvx::rhi::CommandBuffer* cb = ctx.commandBuffer();
    cb->setGraphicsPipeline(d->pipeline.get());
    for (const auto& e : queue.entries()) {
        const mvx::rhi::CommandBuffer::DynamicOffset dyn{1, e.payload * d->stride};
        cb->setShaderResources(d->srb.get(), 1, &dyn);
        cb->draw(4);
        ctx.countDraw();
    }
}

mvx::RenderGraph makeAppRenderGraph()
{
    mvx::RenderGraph g;
    g.addPass<mvx::OpaquePass>(g.viewColor(), g.viewDepth());
    g.addPass<mvx::TransparentPass>(g.viewColor(), g.viewDepth());
    g.addPass<OverlayPass>(g.viewColor(), g.viewDepth());
    return g;
}

} // namespace consumer
