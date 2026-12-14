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
#include "ShaderRegistration.hpp"
#include <mvx/rendering/ABufferTargets.hpp>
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
    bool abuffer;
    int samples;
    rhi::RenderPassDescriptor* rp;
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
        h = h * 31 + (k.abuffer ? 1 : 0);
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
    rhi::GraphicsPipeline* pipeline = nullptr;
    std::uint32_t dynamicOffset = 0;
    bool aBuffer = false;   ///< appends to the A-buffer (its bindings)
};

} // namespace

struct MeshRenderer::Impl {
    rhi::Shader vs, fs, fsOit, fsPeel, fsABuffer;
    RhiPtr<rhi::Buffer> viewUbo;
    RhiPtr<rhi::Buffer> objectUbo;
    RhiPtr<rhi::ShaderResourceBindings> srb;
    std::uint32_t objectStride = 0;
    std::uint32_t objectCapacity = 0;
    std::unordered_map<PipelineKey, RhiPtr<rhi::GraphicsPipeline>, PipelineKeyHash> pipelines;
    std::unordered_map<const rhi::GraphicsPipeline*, std::uint32_t> pipelineIndex;
    std::vector<Draw> draws;
    // depth peeling: bindings with the extra depth inputs, one per (previous depth, flag buffer)
    RhiPtr<rhi::Sampler> peelSampler;
    RhiPtr<rhi::Buffer> peelFlagFirst, peelFlagNext;
    std::map<std::tuple<const void*, const void*, const void*>, RhiPtr<rhi::ShaderResourceBindings>> peelSrbs;
    const PeelTargets* peelOwner = nullptr;
    // A-buffer: the shared uniforms plus the lists, rebuilt when the A-buffer or the object buffer changes
    RhiPtr<rhi::ShaderResourceBindings> abSrb;
    std::uint64_t abGeneration = 0;
    bool wireframeWarned = false;
    bool ready = false;

    bool rebuildObjectBuffer(rhi::Device* rhi, std::uint32_t capacity)
    {
        objectUbo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer,
                                         static_cast<std::uint32_t>(objectStride) * capacity));
        if (!objectUbo->create())
            return false;
        objectCapacity = capacity;
        srb->setBindings(
            {rhi::ShaderResourceBinding::uniformBuffer(0, rhi::ShaderResourceBinding::VertexStage |
                                                              rhi::ShaderResourceBinding::FragmentStage,
                                                      viewUbo.get()),
             rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(
                 1, rhi::ShaderResourceBinding::VertexStage | rhi::ShaderResourceBinding::FragmentStage,
                 objectUbo.get(), sizeof(ObjectUbo))});
        peelSrbs.clear(); // they reference the old object buffer
        abSrb.reset();
        abGeneration = 0;
        return srb->create(); // re-create in place: existing pipelines stay layout-compatible
    }

    /// Bindings for peel layer `layer` (0 = nearest): the shared uniforms plus the previous layer's
    /// depth (ignored by the shader for layer 0), the opaque depth and the "has previous layer" flag.
    rhi::ShaderResourceBindings* peelSrb(GraphicsContext& gfx, PeelTargets* peel, int layer)
    {
        rhi::Device* rhi = gfx.rhi();
        if (peelOwner != peel) {
            peelSrbs.clear();
            peelOwner = peel;
        }
        if (!peelSampler) {
            peelSampler = adopt(rhi->newSampler(rhi::Sampler::Nearest, rhi::Sampler::Nearest, rhi::Sampler::None,
                                                rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
            peelSampler->create();
            peelFlagFirst = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, 16));
            peelFlagNext = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, 16));
            if (!peelFlagFirst->create() || !peelFlagNext->create())
                return nullptr;
        }
        rhi::Texture* prev = layer == 0 ? peel->opaqueDepth() : peel->depthTexture(layer - 1);
        rhi::Buffer* flag = layer == 0 ? peelFlagFirst.get() : peelFlagNext.get();
        const auto key = std::make_tuple<const void*, const void*, const void*>(prev, peel->opaqueDepth(), flag);
        if (auto it = peelSrbs.find(key); it != peelSrbs.end())
            return it->second.get();
        auto s = adopt(rhi->newShaderResourceBindings());
        const auto frag = rhi::ShaderResourceBinding::FragmentStage;
        s->setBindings({rhi::ShaderResourceBinding::uniformBuffer(
                            0, rhi::ShaderResourceBinding::VertexStage | frag, viewUbo.get()),
                        rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(
                            1, rhi::ShaderResourceBinding::VertexStage | frag, objectUbo.get(), sizeof(ObjectUbo)),
                        rhi::ShaderResourceBinding::sampledTexture(2, frag, prev, peelSampler.get()),
                        rhi::ShaderResourceBinding::sampledTexture(3, frag, peel->opaqueDepth(), peelSampler.get()),
                        rhi::ShaderResourceBinding::uniformBuffer(4, frag, flag)});
        if (!s->create())
            return nullptr;
        return peelSrbs.emplace(key, std::move(s)).first->second.get();
    }

    /// Bindings of the A-buffer draws: the shared uniforms and the lists of `ab`.
    rhi::ShaderResourceBindings* aBufferSrb(GraphicsContext& gfx, const ABufferTargets* ab)
    {
        if (abSrb && abGeneration == ab->generation())
            return abSrb.get();
        auto s = adopt(gfx.rhi()->newShaderResourceBindings());
        const auto vf = rhi::ShaderResourceBinding::VertexStage | rhi::ShaderResourceBinding::FragmentStage;
        std::vector<rhi::ShaderResourceBinding> b{
            rhi::ShaderResourceBinding::uniformBuffer(0, vf, viewUbo.get()),
            rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(1, vf, objectUbo.get(), sizeof(ObjectUbo))};
        ab->appendBindings(b);
        s->setBindings(std::move(b));
        if (!s->create())
            return nullptr;
        abSrb = std::move(s);
        abGeneration = ab->generation();
        return abSrb.get();
    }

    rhi::GraphicsPipeline* pipelineFor(GraphicsContext& gfx, const PipelineKey& key, rhi::ShaderResourceBindings* layoutSrb)
    {
        if (auto it = pipelines.find(key); it != pipelines.end())
            return it->second.get();
        rhi::Device* rhi = gfx.rhi();
        auto p = adopt(rhi->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, vs},
                            {rhi::ShaderStage::Fragment, key.abuffer ? fsABuffer : key.peel ? fsPeel : key.oit ? fsOit : fs}});
        rhi::VertexInputLayout layout;
        layout.setBindings({{6 * sizeof(float)}});
        layout.setAttributes({{0, 0, rhi::VertexInputAttribute::Float3, 0},
                              {0, 1, rhi::VertexInputAttribute::Float3, 3 * sizeof(float)}});
        p->setVertexInputLayout(layout);
        p->setSampleCount(key.samples);
        p->setTopology(rhi::GraphicsPipeline::Triangles);
        p->setCullMode(key.doubleSided ? rhi::GraphicsPipeline::None : rhi::GraphicsPipeline::Back);
        p->setFrontFace(rhi::GraphicsPipeline::CCW);
        if (key.wireframe) {
            if (gfx.capabilities().nonFillPolygonMode)
                p->setPolygonMode(rhi::GraphicsPipeline::Line);
            else if (!wireframeWarned) {
                gfx.log().warning("wireframe requested but the device lacks non-fill polygon modes; drawing filled");
                wireframeWarned = true;
            }
        }
        p->setDepthTest(key.depthTest);
        p->setDepthWrite(key.depthWrite);
        p->setDepthOp(rhi::GraphicsPipeline::Less);
        if (key.abuffer) {
            // the shader appends to the lists; nothing reaches the colour attachment
            rhi::GraphicsPipeline::TargetBlend noColor;
            noColor.colorWrite = rhi::GraphicsPipeline::ColorMask(0);
            p->setTargetBlends({noColor});
        } else if (key.peel) {
            // one fragment per pixel per layer: no blending, depth is written for the next layer
        } else if (key.oit) {
            // accumulation: additive; coverage: c' = a + c * (1 - a) (cleared to 0)
            rhi::GraphicsPipeline::TargetBlend accum, coverage;
            accum.enable = true;
            accum.srcColor = accum.srcAlpha = rhi::GraphicsPipeline::One;
            accum.dstColor = accum.dstAlpha = rhi::GraphicsPipeline::One;
            coverage.enable = true;
            coverage.srcColor = coverage.srcAlpha = rhi::GraphicsPipeline::One;
            coverage.dstColor = coverage.dstAlpha = rhi::GraphicsPipeline::OneMinusSrcAlpha;
            p->setTargetBlends({accum, coverage});
        } else if (key.blend) {
            rhi::GraphicsPipeline::TargetBlend blend;
            blend.enable = true;
            blend.srcColor = rhi::GraphicsPipeline::SrcAlpha;
            blend.dstColor = rhi::GraphicsPipeline::OneMinusSrcAlpha;
            blend.srcAlpha = rhi::GraphicsPipeline::One;
            blend.dstAlpha = rhi::GraphicsPipeline::OneMinusSrcAlpha;
            p->setTargetBlends({blend});
        }
        p->setShaderResourceBindings(layoutSrb);
        p->setRenderPassDescriptor(key.rp);
        if (!p->create()) {
            gfx.log().error("MeshRenderer: graphics pipeline creation failed");
            return nullptr;
        }
        rhi::GraphicsPipeline* raw = p.get();
        pipelineIndex.emplace(raw, static_cast<std::uint32_t>(pipelineIndex.size()));
        pipelines.emplace(key, std::move(p));
        return raw;
    }
};

MeshRenderer::MeshRenderer() : d(std::make_unique<Impl>()) {}
MeshRenderer::~MeshRenderer() = default;

void MeshRenderer::initialize(GraphicsContext& gfx)
{
    registerRenderingShaders();
    auto vs = loadShader("mesh.vert");
    auto fs = loadShader("mesh.frag");
    auto fsOit = loadShader("mesh_oit.frag");
    auto fsPeel = loadShader("mesh_peel.frag");
    auto fsABuffer = loadShader("mesh_abuffer.frag");
    if (!vs || !fs || !fsOit || !fsPeel || !fsABuffer) {
        gfx.log().error("MeshRenderer: built-in shaders are missing from the build");
        return;
    }
    d->vs = vs.value();
    d->fs = fs.value();
    d->fsOit = fsOit.value();
    d->fsPeel = fsPeel.value();
    d->fsABuffer = fsABuffer.value();

    rhi::Device* rhi = gfx.rhi();
    const int align = rhi->ubufAlignment();
    d->objectStride = static_cast<std::uint32_t>((sizeof(ObjectUbo) + align - 1) / align * align);

    d->viewUbo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, sizeof(ViewUbo)));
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
    d->abSrb.reset();
    d->abGeneration = 0;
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

    rhi::ResourceUpdateBatch* up = ctx.updates();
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
        ABufferTargets* aBuffer = blend ? ctx.aBuffer() : nullptr;
        const bool abuffer = aBuffer != nullptr;
        PeelTargets* peelTargets = blend && !abuffer ? ctx.peelTargets() : nullptr;
        const bool peel = peelTargets != nullptr;
        rhi::RenderPassDescriptor* oitRp = (blend && !peel && !abuffer) ? ctx.oitRenderPassDescriptor() : nullptr;
        const bool oit = oitRp != nullptr;
        rhi::RenderPassDescriptor* rp = peel ? peelTargets->renderPassDescriptor()
                                            : oit ? oitRp : ctx.renderPassDescriptor();
        // A-buffer: depth tested against the opaque depth like any translucent surface, never written.
        const PipelineKey key{m->wireframe, m->doubleSided, peel ? true : m->depthTest,
                              peel ? true : (m->depthWrite && !blend), blend, oit, peel, abuffer,
                              (oit || peel) ? 1 : ctx.sampleCount(), rp};
        rhi::ShaderResourceBindings* layoutSrb = peel      ? d->peelSrb(gfx, peelTargets, 0)
                                                 : abuffer ? d->aBufferSrb(gfx, aBuffer)
                                                           : d->srb.get();
        rhi::GraphicsPipeline* pipeline = layoutSrb ? d->pipelineFor(gfx, key, layoutSrb) : nullptr;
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
        const std::uint32_t offset = drawIndex * d->objectStride;
        up->updateDynamicBuffer(d->objectUbo.get(), offset, sizeof(ObjectUbo), &ou);
        d->draws.push_back({gm, pipeline, offset, abuffer});

        const double depth = view.normalizedDepth({m->worldDouble.at(0, 3), m->worldDouble.at(1, 3), m->worldDouble.at(2, 3)});
        const std::uint32_t layer = m->layerMask ? static_cast<std::uint32_t>(std::countr_zero(m->layerMask)) : 0u;
        if (abuffer)
            ctx.submit(categories::ABufferSurface,
                       sortkey::opaque(layer, m->priority, d->pipelineIndex[pipeline], 0, 0.0), drawIndex);
        else if (peel)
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
    rhi::CommandBuffer* cb = ctx.commandBuffer();
    rhi::GraphicsPipeline* bound = nullptr;
    for (const RenderQueueEntry& e : queue.entries()) {
        const Draw& draw = d->draws[e.payload];
        if (draw.pipeline != bound) {
            cb->setGraphicsPipeline(draw.pipeline);
            bound = draw.pipeline;
        }
        const rhi::CommandBuffer::DynamicOffset dyn{1, draw.dynamicOffset};
        rhi::ShaderResourceBindings* srb = d->srb.get();
        if (ctx.peel() && ctx.peelLayer() >= 0)
            srb = d->peelSrb(ctx.graphics(), ctx.peel(), ctx.peelLayer());
        else if (ctx.aBuffer() && draw.aBuffer)
            srb = d->aBufferSrb(ctx.graphics(), ctx.aBuffer());
        if (!srb)
            continue;
        cb->setShaderResources(srb, 1, &dyn);
        const rhi::CommandBuffer::VertexInput vin(draw.mesh->vertexBuffer.get(), 0);
        cb->setVertexInput(0, 1, &vin, draw.mesh->indexBuffer.get(), 0, rhi::CommandBuffer::IndexUInt32);
        cb->drawIndexed(draw.mesh->indexCount);
        ctx.countDraw();
    }
}

} // namespace mvx
