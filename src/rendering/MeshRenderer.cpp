// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/MeshRenderer.hpp>

#include <bit>
#include <cstring>
#include <unordered_map>

#include <map>
#include <tuple>

#include <mvx/graphics/ShaderLoader.hpp>
#include <mvx/rendering/PeelTargets.hpp>

namespace mvx {

namespace {

struct ViewUbo {
    float viewProj[16];
    float lightDir[4];
    float lightColor[4];
    float eye[4];
    float clip[RenderView::kMaxClipPlanes][4];
    std::int32_t clipCount[4];
};

struct ObjectUbo {
    float model[16];
    float normalMatrix[16];
    float baseColor[4];
    float material[4];
    std::int32_t flags[4]; // x: ShadingModel
};

struct PipelineKey {
    bool wireframe, doubleSided, depthTest, depthWrite, blend;
    bool oit;
    bool peel;
    int samples;
    QRhiRenderPassDescriptor* rp;
    friend bool operator==(const PipelineKey&, const PipelineKey&) = default;
};
struct PipelineKeyHash {
    std::size_t operator()(const PipelineKey& k) const noexcept
    {
        std::size_t h = std::hash<const void*>{}(k.rp);
        h = h * 31 + (k.wireframe ? 1 : 0);
        h = h * 31 + (k.doubleSided ? 1 : 0);
        h = h * 31 + (k.depthTest ? 1 : 0);
        h = h * 31 + (k.depthWrite ? 1 : 0);
        h = h * 31 + (k.blend ? 1 : 0);
        h = h * 31 + static_cast<std::size_t>(k.samples);
        h = h * 31 + (k.oit ? 1 : 0);
        h = h * 31 + (k.peel ? 1 : 0);
        return h;
    }
};

Mat4 transpose(const Mat4& m)
{
    Mat4 t;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            t.at(r, c) = m.at(c, r);
    return t;
}

struct Draw {
    const GpuMesh* mesh = nullptr;
    QRhiGraphicsPipeline* pipeline = nullptr;
    quint32 dynamicOffset = 0;
};

} // namespace

struct MeshRenderer::Impl {
    QShader vs, fs, fsOit, fsPeel;
    RhiPtr<QRhiBuffer> viewUbo;
    RhiPtr<QRhiBuffer> objectUbo;
    RhiPtr<QRhiShaderResourceBindings> srb;
    quint32 objectStride = 0;
    std::uint32_t objectCapacity = 0;
    std::unordered_map<PipelineKey, RhiPtr<QRhiGraphicsPipeline>, PipelineKeyHash> pipelines;
    std::unordered_map<const QRhiGraphicsPipeline*, std::uint32_t> pipelineIndex;
    std::vector<Draw> draws;
    // depth peeling: bindings with the extra depth inputs, one per (previous depth, flag buffer)
    RhiPtr<QRhiSampler> peelSampler;
    RhiPtr<QRhiBuffer> peelFlagFirst, peelFlagNext;
    std::map<std::tuple<const void*, const void*, const void*>, RhiPtr<QRhiShaderResourceBindings>> peelSrbs;
    const PeelTargets* peelOwner = nullptr;
    bool wireframeWarned = false;
    bool ready = false;

    bool rebuildObjectBuffer(QRhi* rhi, std::uint32_t capacity)
    {
        objectUbo = adopt(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer,
                                         static_cast<quint32>(objectStride) * capacity));
        if (!objectUbo->create())
            return false;
        objectCapacity = capacity;
        srb->setBindings(
            {QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage |
                                                              QRhiShaderResourceBinding::FragmentStage,
                                                      viewUbo.get()),
             QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(
                 1, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage,
                 objectUbo.get(), sizeof(ObjectUbo))});
        peelSrbs.clear(); // they reference the old object buffer
        return srb->create(); // re-create in place: existing pipelines stay layout-compatible
    }

    /// Bindings for peel layer `layer` (0 = nearest): the shared uniforms plus the previous layer's
    /// depth (ignored by the shader for layer 0), the opaque depth and the "has previous layer" flag.
    QRhiShaderResourceBindings* peelSrb(GraphicsContext& gfx, PeelTargets* peel, int layer)
    {
        QRhi* rhi = gfx.rhi();
        if (peelOwner != peel) {
            peelSrbs.clear();
            peelOwner = peel;
        }
        if (!peelSampler) {
            peelSampler = adopt(rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
                                                QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
            peelSampler->create();
            peelFlagFirst = adopt(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16));
            peelFlagNext = adopt(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16));
            if (!peelFlagFirst->create() || !peelFlagNext->create())
                return nullptr;
        }
        QRhiTexture* prev = layer == 0 ? peel->depthTexture(1) : peel->depthTexture((layer - 1) & 1);
        QRhiBuffer* flag = layer == 0 ? peelFlagFirst.get() : peelFlagNext.get();
        const auto key = std::make_tuple<const void*, const void*, const void*>(prev, peel->opaqueDepth(), flag);
        if (auto it = peelSrbs.find(key); it != peelSrbs.end())
            return it->second.get();
        auto s = adopt(rhi->newShaderResourceBindings());
        const auto frag = QRhiShaderResourceBinding::FragmentStage;
        s->setBindings({QRhiShaderResourceBinding::uniformBuffer(
                            0, QRhiShaderResourceBinding::VertexStage | frag, viewUbo.get()),
                        QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(
                            1, QRhiShaderResourceBinding::VertexStage | frag, objectUbo.get(), sizeof(ObjectUbo)),
                        QRhiShaderResourceBinding::sampledTexture(2, frag, prev, peelSampler.get()),
                        QRhiShaderResourceBinding::sampledTexture(3, frag, peel->opaqueDepth(), peelSampler.get()),
                        QRhiShaderResourceBinding::uniformBuffer(4, frag, flag)});
        if (!s->create())
            return nullptr;
        return peelSrbs.emplace(key, std::move(s)).first->second.get();
    }

    QRhiGraphicsPipeline* pipelineFor(GraphicsContext& gfx, const PipelineKey& key, QRhiShaderResourceBindings* layoutSrb)
    {
        if (auto it = pipelines.find(key); it != pipelines.end())
            return it->second.get();
        QRhi* rhi = gfx.rhi();
        auto p = adopt(rhi->newGraphicsPipeline());
        p->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, key.peel ? fsPeel : key.oit ? fsOit : fs}});
        QRhiVertexInputLayout layout;
        layout.setBindings({{6 * sizeof(float)}});
        layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float3, 0},
                              {0, 1, QRhiVertexInputAttribute::Float3, 3 * sizeof(float)}});
        p->setVertexInputLayout(layout);
        p->setSampleCount(key.samples);
        p->setTopology(QRhiGraphicsPipeline::Triangles);
        p->setCullMode(key.doubleSided ? QRhiGraphicsPipeline::None : QRhiGraphicsPipeline::Back);
        p->setFrontFace(QRhiGraphicsPipeline::CCW);
        if (key.wireframe) {
            if (gfx.capabilities().nonFillPolygonMode)
                p->setPolygonMode(QRhiGraphicsPipeline::Line);
            else if (!wireframeWarned) {
                gfx.log().warning("wireframe requested but the device lacks non-fill polygon modes; drawing filled");
                wireframeWarned = true;
            }
        }
        p->setDepthTest(key.depthTest);
        p->setDepthWrite(key.depthWrite);
        p->setDepthOp(QRhiGraphicsPipeline::Less);
        if (key.peel) {
            // one fragment per pixel per layer: no blending, depth is written for the next layer
        } else if (key.oit) {
            // accumulation: additive; coverage: c' = a + c * (1 - a) (cleared to 0)
            QRhiGraphicsPipeline::TargetBlend accum, coverage;
            accum.enable = true;
            accum.srcColor = accum.srcAlpha = QRhiGraphicsPipeline::One;
            accum.dstColor = accum.dstAlpha = QRhiGraphicsPipeline::One;
            coverage.enable = true;
            coverage.srcColor = coverage.srcAlpha = QRhiGraphicsPipeline::One;
            coverage.dstColor = coverage.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
            p->setTargetBlends({accum, coverage});
        } else if (key.blend) {
            QRhiGraphicsPipeline::TargetBlend blend;
            blend.enable = true;
            blend.srcColor = QRhiGraphicsPipeline::SrcAlpha;
            blend.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
            blend.srcAlpha = QRhiGraphicsPipeline::One;
            blend.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
            p->setTargetBlends({blend});
        }
        p->setShaderResourceBindings(layoutSrb);
        p->setRenderPassDescriptor(key.rp);
        if (!p->create()) {
            gfx.log().error("MeshRenderer: graphics pipeline creation failed");
            return nullptr;
        }
        QRhiGraphicsPipeline* raw = p.get();
        pipelineIndex.emplace(raw, static_cast<std::uint32_t>(pipelineIndex.size()));
        pipelines.emplace(key, std::move(p));
        return raw;
    }
};

MeshRenderer::MeshRenderer() : d(std::make_unique<Impl>()) {}
MeshRenderer::~MeshRenderer() = default;

void MeshRenderer::initialize(GraphicsContext& gfx)
{
    auto vs = loadShader(":/mvx/shaders/mesh.vert.qsb");
    auto fs = loadShader(":/mvx/shaders/mesh.frag.qsb");
    auto fsOit = loadShader(":/mvx/shaders/mesh_oit.frag.qsb");
    auto fsPeel = loadShader(":/mvx/shaders/mesh_peel.frag.qsb");
    if (!vs || !fs || !fsOit || !fsPeel) {
        gfx.log().error("MeshRenderer: built-in shaders are missing from the build");
        return;
    }
    d->vs = vs.value();
    d->fs = fs.value();
    d->fsOit = fsOit.value();
    d->fsPeel = fsPeel.value();

    QRhi* rhi = gfx.rhi();
    const int align = rhi->ubufAlignment();
    d->objectStride = static_cast<quint32>((sizeof(ObjectUbo) + align - 1) / align * align);

    d->viewUbo = adopt(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(ViewUbo)));
    if (!d->viewUbo->create())
        return;
    d->srb = adopt(rhi->newShaderResourceBindings());
    d->ready = d->rebuildObjectBuffer(rhi, 64);
}

void MeshRenderer::releaseResources(GraphicsContext&)
{
    d->pipelines.clear();
    d->pipelineIndex.clear();
    d->peelSrbs.clear();
    d->peelOwner = nullptr;
    d->peelSampler.reset();
    d->peelFlagFirst.reset();
    d->peelFlagNext.reset();
    d->srb.reset();
    d->viewUbo.reset();
    d->objectUbo.reset();
    d->draws.clear();
    d->ready = false;
}

void MeshRenderer::prepare(const RenderScene& scene, FramePrepareContext& ctx)
{
    d->draws.clear();
    if (!d->ready)
        return;
    GraphicsContext& gfx = ctx.graphics();
    const RenderView& view = ctx.view();

    // eligible items
    std::vector<const MeshItem*> items;
    for (const MeshItem& m : scene.meshes()) {
        if (m.renderer.isValid() && !(m.renderer == kId))
            continue; // explicitly routed to another renderer
        if ((m.layerMask & view.layerMask) == 0)
            continue;
        items.push_back(&m);
    }
    if (items.empty())
        return;
    if (items.size() > d->objectCapacity) {
        const auto cap = static_cast<std::uint32_t>(std::max<std::size_t>(items.size(), d->objectCapacity * 2));
        if (!d->rebuildObjectBuffer(gfx.rhi(), cap)) {
            gfx.log().error("MeshRenderer: cannot grow the object uniform buffer");
            d->ready = false;
            return;
        }
    }

    QRhiResourceUpdateBatch* up = ctx.updates();
    if (ctx.peelTargets() && d->peelSrb(gfx, ctx.peelTargets(), 0)) { // also creates the flag buffers
        const float first[4] = {0, 0, 0, 0}, next[4] = {1, 0, 0, 0};
        up->updateDynamicBuffer(d->peelFlagFirst.get(), 0, sizeof(first), first);
        up->updateDynamicBuffer(d->peelFlagNext.get(), 0, sizeof(next), next);
    }
    ViewUbo vu{};
    std::memcpy(vu.viewProj, view.viewProjection.m.data(), sizeof(vu.viewProj));
    vu.lightDir[0] = view.lighting.directionToLight.x;
    vu.lightDir[1] = view.lighting.directionToLight.y;
    vu.lightDir[2] = view.lighting.directionToLight.z;
    vu.lightColor[0] = view.lighting.color.x;
    vu.lightColor[1] = view.lighting.color.y;
    vu.lightColor[2] = view.lighting.color.z;
    vu.eye[0] = static_cast<float>(view.cameraPosition.x);
    vu.eye[1] = static_cast<float>(view.cameraPosition.y);
    vu.eye[2] = static_cast<float>(view.cameraPosition.z);
    for (int i = 0; i < view.clipPlaneCount; ++i) {
        vu.clip[i][0] = view.clipPlanes[i].normal.x;
        vu.clip[i][1] = view.clipPlanes[i].normal.y;
        vu.clip[i][2] = view.clipPlanes[i].normal.z;
        vu.clip[i][3] = view.clipPlanes[i].offset;
    }
    vu.clipCount[0] = view.clipPlaneCount;
    up->updateDynamicBuffer(d->viewUbo.get(), 0, sizeof(ViewUbo), &vu);

    for (const MeshItem* m : items) {
        const GpuMesh* gm = ctx.meshes().acquire(m->mesh, up);
        if (!gm)
            continue;
        const bool blend = m->opacity < 1.0f;
        PeelTargets* peelTargets = blend ? ctx.peelTargets() : nullptr;
        const bool peel = peelTargets != nullptr;
        QRhiRenderPassDescriptor* oitRp = (blend && !peel) ? ctx.oitRenderPassDescriptor() : nullptr;
        const bool oit = oitRp != nullptr;
        QRhiRenderPassDescriptor* rp = peel ? peelTargets->renderPassDescriptor()
                                            : oit ? oitRp : ctx.renderPassDescriptor();
        const PipelineKey key{m->wireframe, m->doubleSided, peel ? true : m->depthTest,
                              peel ? true : (m->depthWrite && !blend), blend, oit, peel,
                              (oit || peel) ? 1 : ctx.sampleCount(), rp};
        QRhiShaderResourceBindings* layoutSrb = peel ? d->peelSrb(gfx, peelTargets, 0) : d->srb.get();
        QRhiGraphicsPipeline* pipeline = layoutSrb ? d->pipelineFor(gfx, key, layoutSrb) : nullptr;
        if (!pipeline)
            continue;

        const auto drawIndex = static_cast<std::uint32_t>(d->draws.size());
        ObjectUbo ou{};
        std::memcpy(ou.model, m->world.m.data(), sizeof(ou.model));
        const auto inv = inverse(m->worldDouble);
        const Mat4f nm = toFloat(inv ? transpose(*inv) : Mat4{});
        std::memcpy(ou.normalMatrix, nm.m.data(), sizeof(ou.normalMatrix));
        ou.baseColor[0] = m->baseColor.x;
        ou.baseColor[1] = m->baseColor.y;
        ou.baseColor[2] = m->baseColor.z;
        ou.baseColor[3] = m->baseColor.w * m->opacity;
        ou.material[0] = m->ambient;
        ou.material[1] = m->diffuse;
        ou.material[2] = m->specular;
        ou.material[3] = m->shininess;
        ou.flags[0] = static_cast<std::int32_t>(m->shading);
        const quint32 offset = drawIndex * d->objectStride;
        up->updateDynamicBuffer(d->objectUbo.get(), offset, sizeof(ObjectUbo), &ou);
        d->draws.push_back({gm, pipeline, offset});

        const double depth = view.normalizedDepth({m->worldDouble.at(0, 3), m->worldDouble.at(1, 3), m->worldDouble.at(2, 3)});
        const std::uint32_t layer = m->layerMask ? static_cast<std::uint32_t>(std::countr_zero(m->layerMask)) : 0u;
        if (peel)
            ctx.submit(categories::Peeled, sortkey::opaque(layer, m->priority, d->pipelineIndex[pipeline], 0, 0.0),
                       drawIndex);
        else if (oit)
            ctx.submit(categories::OitTransparent, sortkey::opaque(layer, m->priority, d->pipelineIndex[pipeline], 0, 0.0),
                       drawIndex);
        else if (blend)
            ctx.submit(categories::Transparent, sortkey::transparent(layer, m->priority, depth), drawIndex);
        else
            ctx.submit(categories::Opaque,
                       sortkey::opaque(layer, m->priority, d->pipelineIndex[pipeline], 0, depth), drawIndex);
    }
}

void MeshRenderer::render(RenderContext& ctx, const RenderQueue& queue)
{
    QRhiCommandBuffer* cb = ctx.commandBuffer();
    QRhiGraphicsPipeline* bound = nullptr;
    for (const RenderQueueEntry& e : queue.entries()) {
        const Draw& draw = d->draws[e.payload];
        if (draw.pipeline != bound) {
            cb->setGraphicsPipeline(draw.pipeline);
            bound = draw.pipeline;
        }
        const QRhiCommandBuffer::DynamicOffset dyn{1, draw.dynamicOffset};
        QRhiShaderResourceBindings* srb = d->srb.get();
        if (ctx.peel() && ctx.peelLayer() >= 0)
            srb = d->peelSrb(ctx.graphics(), ctx.peel(), ctx.peelLayer());
        cb->setShaderResources(srb, 1, &dyn);
        const QRhiCommandBuffer::VertexInput vin(draw.mesh->vertexBuffer.get(), 0);
        cb->setVertexInput(0, 1, &vin, draw.mesh->indexBuffer.get(), 0, QRhiCommandBuffer::IndexUInt32);
        cb->drawIndexed(draw.mesh->indexCount);
        ctx.countDraw();
    }
}

} // namespace mvx
