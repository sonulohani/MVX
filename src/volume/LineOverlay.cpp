// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/volume/LineOverlay.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <functional>
#include <unordered_map>

#include <mvx/graphics/ShaderLoader.hpp>
#include "ShaderRegistration.hpp"

namespace mvx {

namespace {

struct LineUbo {
    float viewProj[16];
    float params[4]; // x: width in pixels, y: viewport width, z: viewport height
};

struct PipelineKey {
    int samples;
    rhi::RenderPassDescriptor* rp;
    friend bool operator==(const PipelineKey&, const PipelineKey&) = default;
};
struct PipelineKeyHash {
    std::size_t operator()(const PipelineKey& k) const noexcept
    {
        return std::hash<const void*>{}(k.rp) * 31 + static_cast<std::size_t>(k.samples);
    }
};

struct Draw {
    std::uint32_t uboOffset = 0;
    std::uint32_t firstInstance = 0;
    std::uint32_t instances = 0;
};

constexpr std::uint32_t kInstanceStride = 10 * sizeof(float); // p0, p1, color

} // namespace

std::function<std::optional<LineOverlayItem>(const ExtractContext&, const LineOverlayComponent&)> lineOverlayExtractor()
{
    return [](const ExtractContext& ctx, const LineOverlayComponent& c) -> std::optional<LineOverlayItem> {
        if (c.segments.empty())
            return std::nullopt;
        LineOverlayItem item;
        item.entity = ctx.entity;
        item.widthPixels = c.widthPixels;
        item.segments.reserve(c.segments.size());
        for (const LineSegment& s : c.segments) {
            const Vec3 a = transformPoint(ctx.world, s.a), b = transformPoint(ctx.world, s.b);
            item.segments.push_back({{static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z)},
                                     {static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.z)},
                                     s.color});
        }
        if (const auto* p = ctx.scene.tryGetComponent<RenderPropertiesComponent>(ctx.entity))
            item.priority = p->renderPriority;
        if (const auto* l = ctx.scene.tryGetComponent<RenderLayerComponent>(ctx.entity))
            item.layerMask = l->mask;
        return item;
    };
}

struct LineOverlayRenderer::Impl {
    rhi::Shader vs, fs;
    RhiPtr<rhi::Buffer> ubo, vbo;
    RhiPtr<rhi::ShaderResourceBindings> srb;
    std::uint32_t uboStride = 0;
    std::uint32_t uboCapacity = 0;
    std::uint32_t vboCapacity = 0; // in instances
    std::unordered_map<PipelineKey, RhiPtr<rhi::GraphicsPipeline>, PipelineKeyHash> pipelines;
    std::vector<Draw> draws;
    rhi::GraphicsPipeline* current = nullptr; // for the frame being prepared
    bool ready = false;

    bool growUbo(rhi::Device* rhi, std::uint32_t count)
    {
        ubo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, uboStride * count));
        if (!ubo->create())
            return false;
        uboCapacity = count;
        srb = adopt(rhi->newShaderResourceBindings());
        srb->setBindings({rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(
            0, rhi::ShaderResourceBinding::VertexStage, ubo.get(), sizeof(LineUbo))});
        return srb->create();
    }

    bool growVbo(rhi::Device* rhi, std::uint32_t instances)
    {
        vbo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::VertexBuffer, kInstanceStride * instances));
        if (!vbo->create())
            return false;
        vboCapacity = instances;
        return true;
    }

    rhi::GraphicsPipeline* pipelineFor(GraphicsContext& gfx, const PipelineKey& key)
    {
        if (auto it = pipelines.find(key); it != pipelines.end())
            return it->second.get();
        auto p = adopt(gfx.rhi()->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, vs}, {rhi::ShaderStage::Fragment, fs}});
        rhi::VertexInputLayout layout;
        layout.setBindings({{kInstanceStride, rhi::VertexInputBinding::PerInstance}});
        layout.setAttributes({{0, 0, rhi::VertexInputAttribute::Float3, 0},
                              {0, 1, rhi::VertexInputAttribute::Float3, 3 * sizeof(float)},
                              {0, 2, rhi::VertexInputAttribute::Float4, 6 * sizeof(float)}});
        p->setVertexInputLayout(layout);
        p->setSampleCount(key.samples);
        p->setTopology(rhi::GraphicsPipeline::Triangles);
        p->setCullMode(rhi::GraphicsPipeline::None);
        p->setDepthTest(false);
        p->setDepthWrite(false);
        rhi::GraphicsPipeline::TargetBlend blend; // straight alpha
        blend.enable = true;
        blend.srcColor = rhi::GraphicsPipeline::SrcAlpha;
        blend.dstColor = rhi::GraphicsPipeline::OneMinusSrcAlpha;
        blend.srcAlpha = rhi::GraphicsPipeline::One;
        blend.dstAlpha = rhi::GraphicsPipeline::OneMinusSrcAlpha;
        p->setTargetBlends({blend});
        p->setShaderResourceBindings(srb.get());
        p->setRenderPassDescriptor(key.rp);
        if (!p->create()) {
            gfx.log().error("LineOverlayRenderer: graphics pipeline creation failed");
            return nullptr;
        }
        rhi::GraphicsPipeline* raw = p.get();
        pipelines.emplace(key, std::move(p));
        return raw;
    }
};

LineOverlayRenderer::LineOverlayRenderer() : d(std::make_unique<Impl>()) {}
LineOverlayRenderer::~LineOverlayRenderer() = default;

void LineOverlayRenderer::initialize(GraphicsContext& gfx)
{
    registerVolumeShaders();
    auto vs = loadShader("line.vert");
    auto fs = loadShader("line.frag");
    if (!vs || !fs) {
        gfx.log().error("LineOverlayRenderer: built-in shaders are missing from the build");
        return;
    }
    d->vs = vs.value();
    d->fs = fs.value();
    rhi::Device* rhi = gfx.rhi();
    const int align = rhi->ubufAlignment();
    d->uboStride = static_cast<std::uint32_t>((sizeof(LineUbo) + align - 1) / align * align);
    d->ready = d->growUbo(rhi, 8) && d->growVbo(rhi, 64);
}

void LineOverlayRenderer::releaseResources(GraphicsContext&)
{
    d->pipelines.clear();
    d->srb.reset();
    d->ubo.reset();
    d->vbo.reset();
    d->draws.clear();
    d->ready = false;
}

void LineOverlayRenderer::prepare(const RenderScene& scene, FramePrepareContext& ctx)
{
    d->draws.clear();
    d->current = nullptr;
    if (!d->ready)
        return;
    const RenderView& view = ctx.view();
    std::vector<const LineOverlayItem*> eligible;
    std::size_t total = 0;
    for (const LineOverlayItem& item : scene.items<LineOverlayItem>())
        if ((item.layerMask & view.layerMask) != 0 && !item.segments.empty()) {
            eligible.push_back(&item);
            total += item.segments.size();
        }
    if (eligible.empty())
        return;
    GraphicsContext& gfx = ctx.graphics();
    if (eligible.size() > d->uboCapacity &&
        !d->growUbo(gfx.rhi(), static_cast<std::uint32_t>(std::max<std::size_t>(eligible.size(), d->uboCapacity * 2)))) {
        gfx.log().error("LineOverlayRenderer: cannot grow the uniform buffer");
        return;
    }
    if (total > d->vboCapacity &&
        !d->growVbo(gfx.rhi(), static_cast<std::uint32_t>(std::max<std::size_t>(total, d->vboCapacity * 2)))) {
        gfx.log().error("LineOverlayRenderer: cannot grow the vertex buffer");
        return;
    }

    rhi::ResourceUpdateBatch* up = ctx.updates();
    const PipelineKey key{ctx.sampleCount(), ctx.renderPassDescriptor()};
    d->current = d->pipelineFor(gfx, key);
    if (!d->current)
        return;

    std::vector<float> data;
    data.reserve(total * 10);
    std::uint32_t first = 0;
    for (const LineOverlayItem* item : eligible) {
        for (const auto& s : item->segments) {
            const float v[10] = {s.a.x, s.a.y, s.a.z, s.b.x, s.b.y, s.b.z, s.color.x, s.color.y, s.color.z, s.color.w};
            data.insert(data.end(), v, v + 10);
        }
        LineUbo u{};
        std::memcpy(u.viewProj, view.viewProjection.m.data(), sizeof(u.viewProj));
        u.params[0] = item->widthPixels;
        u.params[1] = static_cast<float>(view.width);
        u.params[2] = static_cast<float>(view.height);
        const std::size_t drawIndex = d->draws.size();
        const std::uint32_t offset = static_cast<std::uint32_t>(drawIndex) * d->uboStride;
        up->updateDynamicBuffer(d->ubo.get(), offset, sizeof(LineUbo), &u);
        const auto count = static_cast<std::uint32_t>(item->segments.size());
        d->draws.push_back({offset, first, count});
        first += count;

        const std::uint32_t layer = item->layerMask ? static_cast<std::uint32_t>(std::countr_zero(item->layerMask)) : 0u;
        ctx.submit(categories::Transparent, sortkey::transparent(layer, item->priority, 0.0),
                   static_cast<std::uint32_t>(drawIndex));
    }
    up->updateDynamicBuffer(d->vbo.get(), 0, static_cast<std::uint32_t>(data.size() * sizeof(float)), data.data());
}

void LineOverlayRenderer::render(RenderContext& ctx, const RenderQueue& queue)
{
    rhi::CommandBuffer* cb = ctx.commandBuffer();
    if (!d->current)
        return;
    cb->setGraphicsPipeline(d->current);
    const rhi::CommandBuffer::VertexInput input(d->vbo.get(), 0);
    for (const RenderQueueEntry& e : queue.entries()) {
        const Draw& draw = d->draws[e.payload];
        const rhi::CommandBuffer::DynamicOffset dyn{0, draw.uboOffset};
        cb->setShaderResources(d->srb.get(), 1, &dyn);
        cb->setVertexInput(0, 1, &input);
        cb->draw(6, draw.instances, 0, draw.firstInstance);
        ctx.countDraw();
    }
}

} // namespace mvx
