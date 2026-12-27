// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/csg/CsgRenderer.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <functional>
#include <map>
#include <unordered_map>
#include <vector>

#include <mvx/graphics/ShaderLoader.hpp>
#include <mvx/rendering/SlabBindings.hpp>
#include "ShaderRegistration.hpp"
#include "CsgPicker.hpp"

namespace mvx {

namespace {

struct ViewUbo {
    float viewProj[16];
    float view[16];
    float invViewProj[16];
    float eye[4];
    float lightDir[4];
    float lightColor[4];
    std::uint32_t dims[4];   // width, height, fragments per pixel, bases
    float params[4];         // tolerance abs, tolerance rel, max layers, pass
};

struct ObjectUbo {
    float model[16];
    float normalMatrix[16];
    std::uint32_t ids[4];
};
constexpr std::uint32_t kObjectSlots = csg::kMaxOperandsPerView;

struct TablesUbo {
    float opColor[csg::kMaxOperandsPerView][4];
    std::uint32_t opInfo[csg::kMaxOperandsPerView][4];
    float baseColor[csg::kMaxBasesPerView][4];
    float baseMat[csg::kMaxBasesPerView][4];
    std::uint32_t baseInfo[csg::kMaxBasesPerView][4];
    std::uint32_t baseMasks[csg::kMaxBasesPerView][4];
};

constexpr float kPassOpaque = 0.0f, kPassTranslucentLast = 1.0f, kPassTranslucent = 2.0f;   // ViewUbo::params[3]
constexpr std::uint32_t kResolveOpaque = 0xFFFFFFF0u;
constexpr std::uint32_t kResolveBlend = 0xFFFFFFF1u;

Mat4 transpose(const Mat4& m)
{
    Mat4 t;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            t.at(r, c) = m.at(c, r);
    return t;
}

struct PipelineKey {
    int samples;
    rhi::RenderPassDescriptor* rp;          // collect and opaque resolve: the view's
    rhi::RenderPassDescriptor* rpBlend;     // translucent resolve: the view's, or the OIT targets'
    bool oit;
    bool abuffer;                           // translucent resolve appends to the A-buffer
    friend bool operator==(const PipelineKey&, const PipelineKey&) = default;
};
struct PipelineKeyHash {
    std::size_t operator()(const PipelineKey& k) const noexcept
    {
        return (std::hash<const void*>{}(k.rp) * 31 + std::hash<const void*>{}(k.rpBlend)) * 31 + static_cast<std::size_t>(k.samples) * 4 + (k.oit ? 1 : 0) + (k.abuffer ? 2 : 0);
    }
};
struct Pipelines {
    RhiPtr<rhi::GraphicsPipeline> collect, opaque, blend;
};

struct Draw {
    const GpuMesh* mesh = nullptr;
    std::uint32_t instance = 0;  ///< operand index, selects the ObjectUbo slot
};

struct Pending {
    rhi::ReadbackResult result;
    bool done = false;
};

} // namespace

struct CsgRenderer::Impl {
    rhi::Shader collectVs, collectFs, resolveVs, resolveFs, resolveFsOit, resolveFsABuffer;
    SlabFlags slabFlags;
    RhiPtr<rhi::Sampler> depthSampler;
    std::map<SlabBindingKey, RhiPtr<rhi::ShaderResourceBindings>> resolveSrbs;   // per depth interval
    RhiPtr<rhi::Buffer> viewUbo, objectUbo, tablesUbo, counts, records, stats;
    RhiPtr<rhi::ShaderResourceBindings> collectSrb;
    TranslucentRange baseRange;   // opaque depth only: the bindings used while drawing the opaque resolve
    std::uint32_t viewStride = 0;
    int bufW = 0, bufH = 0, bufFpp = 0;
    std::int64_t storageTracked = 0;
    std::unordered_map<PipelineKey, Pipelines, PipelineKeyHash> pipelines;
    rhi::GraphicsPipeline *collectPipeline = nullptr, *opaquePipeline = nullptr, *blendPipeline = nullptr;
    std::vector<Draw> draws;
    bool active = false;
    bool ready = false;
    bool readbackWarned = false, capacityWarned = false;
    CsgCapacity capacity;
    CsgOverflowStats overflow;
    std::vector<std::unique_ptr<Pending>> pending;
    std::vector<std::string> loggedDiagnostics;
    GraphicsContext* gfx = nullptr;
    CsgPicker picker;

    void rebind()
    {
        const auto vf = rhi::ShaderResourceBinding::VertexStage | rhi::ShaderResourceBinding::FragmentStage;
        const auto f = rhi::ShaderResourceBinding::FragmentStage;
        collectSrb->setBindings({rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(0, vf, viewUbo.get(), sizeof(ViewUbo)),
                                 rhi::ShaderResourceBinding::uniformBuffer(1, rhi::ShaderResourceBinding::VertexStage, objectUbo.get()),
                                 rhi::ShaderResourceBinding::bufferLoadStore(2, f, counts.get()),
                                 rhi::ShaderResourceBinding::bufferLoadStore(3, f, records.get()),
                                 rhi::ShaderResourceBinding::bufferLoadStore(4, f, stats.get())});
        collectSrb->create();
        resolveSrbs.clear();   // rebuilt on demand (resolveSrbFor)
    }

    /// Bindings of the resolve draw for the depth interval `range` (created on first use).
    rhi::ShaderResourceBindings* resolveSrbFor(rhi::Device* rhi, const TranslucentRange& range)
    {
        const SlabBindingKey key = slabKey(range, slabFlags);
        if (auto it = resolveSrbs.find(key); it != resolveSrbs.end())
            return it->second.get();
        const auto f = rhi::ShaderResourceBinding::FragmentStage;
        auto srb = adopt(rhi->newShaderResourceBindings());
        std::vector<rhi::ShaderResourceBinding> bindings{
            rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(0, f, viewUbo.get(), sizeof(ViewUbo)),
            rhi::ShaderResourceBinding::uniformBuffer(1, f, tablesUbo.get()),
            rhi::ShaderResourceBinding::bufferLoadStore(2, f, counts.get()),
            rhi::ShaderResourceBinding::bufferLoadStore(3, f, records.get()),
            rhi::ShaderResourceBinding::bufferLoadStore(4, f, stats.get()),
            rhi::ShaderResourceBinding::sampledTexture(5, f, const_cast<rhi::Texture*>(key.opaque), depthSampler.get()),
            rhi::ShaderResourceBinding::sampledTexture(6, f, const_cast<rhi::Texture*>(key.nearDepth), depthSampler.get()),
            rhi::ShaderResourceBinding::sampledTexture(7, f, const_cast<rhi::Texture*>(key.farDepth), depthSampler.get()),
            rhi::ShaderResourceBinding::uniformBuffer(8, f, const_cast<rhi::Buffer*>(key.flags))};
        appendABufferBindings(bindings, key);   // A-buffer lists (TransparencyMode::ABuffer)
        srb->setBindings(std::move(bindings));
        if (!srb->create())
            return nullptr;
        if (resolveSrbs.size() > 64)
            resolveSrbs.clear();   // entries of recreated depth textures are never hit again
        return resolveSrbs.emplace(key, std::move(srb)).first->second.get();
    }

    /// (Re)creates the per-pixel storage for a view size; the counters start at zero.
    bool ensureStorage(GraphicsContext& g, rhi::ResourceUpdateBatch* up, int w, int h, int fpp)
    {
        if (counts && w == bufW && h == bufH && fpp == bufFpp)
            return true;
        rhi::Device* rhi = g.rhi();
        const std::uint32_t pixels = static_cast<std::uint32_t>(w) * static_cast<std::uint32_t>(h);
        auto c = adopt(rhi->newBuffer(rhi::Buffer::Static, rhi::Buffer::StorageBuffer, pixels * csg::kPixelCounterBytes));
        auto r = adopt(rhi->newBuffer(rhi::Buffer::Static, rhi::Buffer::StorageBuffer,
                                      pixels * static_cast<std::uint32_t>(fpp) * csg::kFragmentRecordBytes));
        if (!c->create() || !r->create()) {
            g.log().error("CsgRenderer: cannot allocate the per-pixel fragment storage");
            return false;
        }
        {
            const std::vector<std::uint8_t> zeros(static_cast<std::size_t>(pixels) * csg::kPixelCounterBytes, 0);
            up->uploadStaticBuffer(c.get(), zeros.data());
        }
        if (storageTracked)
            g.trackAllocation(-storageTracked);
        counts = std::move(c);
        records = std::move(r);
        storageTracked = static_cast<std::int64_t>(pixels) * (csg::kPixelCounterBytes + static_cast<std::int64_t>(fpp) * csg::kFragmentRecordBytes);
        g.trackAllocation(storageTracked);
        bufW = w;
        bufH = h;
        bufFpp = fpp;
        rebind();
        return true;
    }

    Pipelines* pipelinesFor(GraphicsContext& g, const PipelineKey& key, rhi::ShaderResourceBindings* resolveLayout)
    {
        if (auto it = pipelines.find(key); it != pipelines.end())
            return &it->second;
        rhi::Device* rhi = g.rhi();
        Pipelines out;

        auto c = adopt(rhi->newGraphicsPipeline());
        c->setShaderStages({{rhi::ShaderStage::Vertex, collectVs}, {rhi::ShaderStage::Fragment, collectFs}});
        rhi::VertexInputLayout layout;
        layout.setBindings({{6 * sizeof(float)}});
        layout.setAttributes({{0, 0, rhi::VertexInputAttribute::Float3, 0},
                              {0, 1, rhi::VertexInputAttribute::Float3, 3 * sizeof(float)}});
        c->setVertexInputLayout(layout);
        c->setSampleCount(key.samples);
        c->setTopology(rhi::GraphicsPipeline::Triangles);
        c->setCullMode(rhi::GraphicsPipeline::None);  // parity needs every crossing, front or back
        c->setDepthTest(true);
        c->setDepthWrite(false);
        c->setDepthOp(rhi::GraphicsPipeline::Less);
        rhi::GraphicsPipeline::TargetBlend noColor;
        noColor.colorWrite = rhi::GraphicsPipeline::ColorMask(0);
        c->setTargetBlends({noColor});
        c->setShaderResourceBindings(collectSrb.get());
        c->setRenderPassDescriptor(key.rp);
        if (!c->create()) {
            g.log().error("CsgRenderer: collect pipeline creation failed");
            return nullptr;
        }
        out.collect = std::move(c);

        auto makeResolve = [&](bool opaque) {
            auto p = adopt(rhi->newGraphicsPipeline());
            p->setShaderStages({{rhi::ShaderStage::Vertex, resolveVs},
                                {rhi::ShaderStage::Fragment, !opaque && key.abuffer ? resolveFsABuffer
                                                             : !opaque && key.oit   ? resolveFsOit
                                                                                    : resolveFs}});
            p->setVertexInputLayout({});
            p->setSampleCount(opaque ? key.samples : (key.oit ? 1 : key.samples));
            p->setTopology(rhi::GraphicsPipeline::Triangles);
            p->setCullMode(rhi::GraphicsPipeline::None);
            // The opaque resolve writes the stack's depth; the translucent one is clipped against the opaque depth
            // copy in the shader and never touches depth.
            p->setDepthTest(opaque);
            p->setDepthWrite(opaque);
            p->setDepthOp(rhi::GraphicsPipeline::Less);
            if (!opaque && key.abuffer) {
                rhi::GraphicsPipeline::TargetBlend noColor;   // the shader appends to the A-buffer
                noColor.colorWrite = rhi::GraphicsPipeline::ColorMask(0);
                p->setTargetBlends({noColor});
            } else if (!opaque && key.oit) {
                rhi::GraphicsPipeline::TargetBlend accum, coverage;   // weighted blended OIT, see MeshRenderer
                accum.enable = true;
                accum.srcColor = accum.srcAlpha = rhi::GraphicsPipeline::One;
                accum.dstColor = accum.dstAlpha = rhi::GraphicsPipeline::One;
                coverage.enable = true;
                coverage.srcColor = coverage.srcAlpha = rhi::GraphicsPipeline::One;
                coverage.dstColor = coverage.dstAlpha = rhi::GraphicsPipeline::OneMinusSrcAlpha;
                p->setTargetBlends({accum, coverage});
            } else if (!opaque) {
                rhi::GraphicsPipeline::TargetBlend blend;  // premultiplied alpha, stacks are composited in the shader
                blend.enable = true;
                blend.srcColor = blend.srcAlpha = rhi::GraphicsPipeline::One;
                blend.dstColor = blend.dstAlpha = rhi::GraphicsPipeline::OneMinusSrcAlpha;
                p->setTargetBlends({blend});
            }
            p->setShaderResourceBindings(resolveLayout);
            p->setRenderPassDescriptor(opaque ? key.rp : key.rpBlend);
            if (!p->create()) {
                g.log().error("CsgRenderer: resolve pipeline creation failed");
                return RhiPtr<rhi::GraphicsPipeline>{};
            }
            return p;
        };
        out.opaque = makeResolve(true);
        out.blend = makeResolve(false);
        if (!out.opaque || !out.blend)
            return nullptr;
        return &pipelines.emplace(key, std::move(out)).first->second;
    }

    void sweepReadbacks()
    {
        std::erase_if(pending, [](const std::unique_ptr<Pending>& p) { return p->done; });
    }

    void onReadback(const std::vector<std::uint8_t>& data)
    {
        if (data.size() < 12)
            return;
        std::uint32_t v[3];
        std::memcpy(v, data.data(), sizeof v);
        const bool fresh = v[0] || v[1] || v[2];
        overflow.droppedFragments += v[0];
        overflow.overflowPixels += v[1];
        overflow.truncatedPixels += v[2];
        if (fresh && gfx)
            gfx->log().warning("CSG overflow: " + std::to_string(v[0]) + " fragments did not fit fragmentsPerPixel, " +
                               std::to_string(v[1]) + " pixels exceeded it, " + std::to_string(v[2]) +
                               " pixels exceeded the " + std::to_string(csg::kMaxResultSurfaces) +
                               "-surface result cap; those pixels may be incorrect (raise fragmentsPerPixel or lower the view size)");
    }
};

CsgRenderer::CsgRenderer() : d(std::make_unique<Impl>()) {}
CsgRenderer::~CsgRenderer() = default;

bool CsgRenderer::active() const noexcept { return d->active; }
CsgCapacity CsgRenderer::capacity() const noexcept { return d->capacity; }
CsgOverflowStats CsgRenderer::overflow() const noexcept { return d->overflow; }
std::uint64_t CsgRenderer::storageBytes() const noexcept { return static_cast<std::uint64_t>(d->storageTracked); }

void CsgRenderer::initialize(GraphicsContext& gfx)
{
    d->gfx = &gfx;
    registerCsgShaders();
    auto cvs = loadShader("csg_collect.vert");
    auto cfs = loadShader("csg_collect.frag");
    auto rvs = loadShader("csg_resolve.vert");
    auto rfs = loadShader("csg_resolve.frag");
    auto rfsOit = loadShader("csg_resolve_oit.frag");
    auto rfsABuffer = loadShader("csg_resolve_abuffer.frag");
    if (!cvs || !cfs || !rvs || !rfs || !rfsOit || !rfsABuffer) {
        gfx.log().error("CsgRenderer: built-in shaders are missing from the build");
        return;
    }
    d->collectVs = cvs.value();
    d->collectFs = cfs.value();
    d->resolveVs = rvs.value();
    d->resolveFs = rfs.value();
    d->resolveFsOit = rfsOit.value();
    d->resolveFsABuffer = rfsABuffer.value();

    rhi::Device* rhi = gfx.rhi();
    const int align = rhi->ubufAlignment();
    auto aligned = [&](std::size_t n) { return static_cast<std::uint32_t>((n + static_cast<std::size_t>(align) - 1) / static_cast<std::size_t>(align) * static_cast<std::size_t>(align)); };
    d->viewStride = aligned(sizeof(ViewUbo));
    d->viewUbo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, d->viewStride * 3));
    d->tablesUbo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, sizeof(TablesUbo)));
    d->stats = adopt(rhi->newBuffer(rhi::Buffer::Static, rhi::Buffer::StorageBuffer, 16));
    d->objectUbo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, sizeof(ObjectUbo) * kObjectSlots));
    if (!d->viewUbo->create() || !d->tablesUbo->create() || !d->stats->create() || !d->objectUbo->create())
        return;
    d->collectSrb = adopt(rhi->newShaderResourceBindings());
    d->depthSampler = adopt(rhi->newSampler(rhi::Sampler::Nearest, rhi::Sampler::Nearest, rhi::Sampler::None,
                                            rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
    if (!d->depthSampler->create() || !d->slabFlags.create(rhi))
        return;
    d->ready = true;
}

void CsgRenderer::releaseResources(GraphicsContext& gfx)
{
    if (rhi::Device* rhi = gfx.rhi())
        rhi->finish();  // outstanding counter readbacks complete now, while this object is alive
    d->sweepReadbacks();
    if (d->storageTracked)
        gfx.trackAllocation(-d->storageTracked);
    d->storageTracked = 0;
    d->pipelines.clear();
    d->collectPipeline = d->opaquePipeline = d->blendPipeline = nullptr;
    d->collectSrb.reset();
    d->resolveSrbs.clear();
    d->slabFlags.reset();
    d->depthSampler.reset();
    d->viewUbo.reset();
    d->objectUbo.reset();
    d->tablesUbo.reset();
    d->counts.reset();
    d->records.reset();
    d->stats.reset();
    d->draws.clear();
    d->picker.release();
    d->bufW = d->bufH = d->bufFpp = 0;
    d->active = false;
    d->ready = false;
}

void CsgRenderer::prepare(const RenderScene& scene, FramePrepareContext& ctx)
{
    d->draws.clear();
    d->active = false;
    d->sweepReadbacks();
    if (!d->ready)
        return;
    GraphicsContext& gfx = ctx.graphics();
    const RenderView& view = ctx.view();

    const auto& diagnostics = scene.snapshot().diagnostics;
    if (diagnostics != d->loggedDiagnostics) {
        for (const std::string& m : diagnostics)
            if (std::find(d->loggedDiagnostics.begin(), d->loggedDiagnostics.end(), m) == d->loggedDiagnostics.end())
                gfx.log().warning(m);
        d->loggedDiagnostics = diagnostics;
    }

    const auto& snaps = scene.items<CsgSnapshot>();
    if (snaps.empty())
        return;
    const CsgSnapshot& snap = snaps.front();

    rhi::ResourceUpdateBatch* up = ctx.updates();

    // Bases visible in this view whose meshes are resident.
    struct Resolved {
        const CsgBaseItem* base;
        const GpuMesh* baseMesh;
        std::vector<std::pair<const CsgOperandItem*, const GpuMesh*>> tools;
    };
    std::vector<Resolved> bases;
    int operandCount = 0;
    for (const CsgBaseItem& b : snap.bases) {
        if ((b.layerMask & view.layerMask) == 0 || static_cast<int>(bases.size()) >= csg::kMaxBasesPerView)
            continue;
        const GpuMesh* bm = ctx.meshes().acquire(b.base.mesh, up);
        if (!bm)
            continue;
        Resolved r{&b, bm, {}};
        for (const CsgOperandItem& t : b.tools) {
            const GpuMesh* tm = ctx.meshes().acquire(t.mesh, up);
            if (tm && operandCount + 1 + static_cast<int>(r.tools.size()) + 1 <= csg::kMaxOperandsPerView)
                r.tools.emplace_back(&t, tm);
        }
        operandCount += 1 + static_cast<int>(r.tools.size());
        bases.push_back(std::move(r));
    }
    if (bases.empty())
        return;

    d->capacity = csgPlanCapacity(view.width, view.height, snap.fragmentsPerPixel, snap.maxLayers);
    if (!d->capacity.ok) {
        if (!d->capacityWarned)
            gfx.log().error("CsgRenderer: the view is too large for the 256 MiB fragment storage cap; CSG is not drawn");
        d->capacityWarned = true;
        return;
    }
    if (d->capacity.reduced && !d->capacityWarned) {
        gfx.log().warning("CsgRenderer: fragmentsPerPixel reduced to " + std::to_string(d->capacity.fragmentsPerPixel) +
                          " (256 MiB fragment storage cap) and layers limited to " + std::to_string(d->capacity.maxLayers));
        d->capacityWarned = true;
    }
    if (!d->ensureStorage(gfx, up, view.width, view.height, d->capacity.fragmentsPerPixel))
        return;
    // Translucent stacks join the scene's transparency mode (docs/unified_transparency.md); the opaque depth copy
    // lets the resolve clip them against opaque geometry without a depth attachment.
    d->slabFlags.update(up);
    d->baseRange = TranslucentRange{};
    d->baseRange.opaqueDepth = ctx.opaqueDepthTexture();
    d->baseRange.aBuffer = ctx.aBuffer();
    rhi::ShaderResourceBindings* layoutSrb = d->resolveSrbFor(gfx.rhi(), d->baseRange);
    const bool oit = ctx.transparencyMode() == TransparencyMode::WeightedBlended;
    const bool abuffer = ctx.transparencyMode() == TransparencyMode::ABuffer;
    Pipelines* pl = layoutSrb ? d->pipelinesFor(gfx, {oit ? 1 : ctx.sampleCount(), ctx.renderPassDescriptor(),
                                                      ctx.translucentRenderPassDescriptor(), oit, abuffer},
                                                layoutSrb)
                              : nullptr;
    if (!pl)
        return;
    d->collectPipeline = pl->collect.get();
    d->opaquePipeline = pl->opaque.get();
    d->blendPipeline = pl->blend.get();

    // view uniforms, one copy per resolve flavour
    ViewUbo vu{};
    std::memcpy(vu.viewProj, view.viewProjection.m.data(), sizeof vu.viewProj);
    const Mat4f viewF = toFloat(view.viewMatrix);
    std::memcpy(vu.view, viewF.m.data(), sizeof vu.view);
    Mat4 vpd;
    for (std::size_t i = 0; i < 16; ++i)
        vpd.m[i] = view.viewProjection.m[i];
    if (const auto inv = inverse(vpd)) {
        const Mat4f invF = toFloat(*inv);
        std::memcpy(vu.invViewProj, invF.m.data(), sizeof vu.invViewProj);
    }
    vu.eye[0] = static_cast<float>(view.cameraPosition.x);
    vu.eye[1] = static_cast<float>(view.cameraPosition.y);
    vu.eye[2] = static_cast<float>(view.cameraPosition.z);
    vu.lightDir[0] = view.lighting.directionToLight.x;
    vu.lightDir[1] = view.lighting.directionToLight.y;
    vu.lightDir[2] = view.lighting.directionToLight.z;
    vu.lightColor[0] = view.lighting.color.x;
    vu.lightColor[1] = view.lighting.color.y;
    vu.lightColor[2] = view.lighting.color.z;
    vu.dims[0] = static_cast<std::uint32_t>(view.width);
    vu.dims[1] = static_cast<std::uint32_t>(view.height);
    vu.dims[2] = static_cast<std::uint32_t>(d->capacity.fragmentsPerPixel);
    vu.dims[3] = static_cast<std::uint32_t>(bases.size());
    vu.params[0] = csg::kDepthToleranceAbs;
    vu.params[1] = csg::kDepthToleranceRel;
    vu.params[2] = static_cast<float>(d->capacity.maxLayers);
    vu.params[3] = kPassOpaque;
    up->updateDynamicBuffer(d->viewUbo.get(), 0, sizeof vu, &vu);
    vu.params[3] = kPassTranslucentLast;
    up->updateDynamicBuffer(d->viewUbo.get(), d->viewStride, sizeof vu, &vu);
    vu.params[3] = kPassTranslucent;
    up->updateDynamicBuffer(d->viewUbo.get(), d->viewStride * 2, sizeof vu, &vu);

    // operand tables and per-draw object uniforms
    TablesUbo tables{};
    std::uint32_t globalIndex = 0;
    auto addOperand = [&](const CsgOperandItem& op, std::uint32_t baseIdx, std::uint32_t local, const GpuMesh* mesh) {
        tables.opColor[globalIndex][0] = op.color.x;
        tables.opColor[globalIndex][1] = op.color.y;
        tables.opColor[globalIndex][2] = op.color.z;
        tables.opInfo[globalIndex][0] = static_cast<std::uint32_t>(op.role == CsgRole::Base ? 0 : op.role == CsgRole::Subtract ? 1 : 2);
        tables.opInfo[globalIndex][1] = local;
        tables.opInfo[globalIndex][2] = (op.role == CsgRole::Subtract && op.colorCutFaces ? 1u : 0u) |
                                        (op.role == CsgRole::Paint && op.paintInside ? 2u : 0u);
        ObjectUbo ou{};
        std::memcpy(ou.model, op.world.m.data(), sizeof ou.model);
        const auto inv = inverse(op.worldDouble);
        const Mat4f nm = toFloat(inv ? transpose(*inv) : Mat4{});
        std::memcpy(ou.normalMatrix, nm.m.data(), sizeof ou.normalMatrix);
        ou.ids[0] = globalIndex;
        ou.ids[1] = baseIdx;
        up->updateDynamicBuffer(d->objectUbo.get(), globalIndex * sizeof(ObjectUbo), sizeof ou, &ou);
        d->draws.push_back({mesh, globalIndex});
        ++globalIndex;
    };
    for (std::uint32_t b = 0; b < bases.size(); ++b) {
        const Resolved& r = bases[b];
        const std::uint32_t first = globalIndex;
        addOperand(r.base->base, b, 0, r.baseMesh);
        std::uint32_t sub = 0, paint = 0, local = 1;
        for (const auto& [tool, mesh] : r.tools) {
            (tool->role == CsgRole::Subtract ? sub : paint) |= 1u << local;
            addOperand(*tool, b, local, mesh);
            ++local;
        }
        tables.baseColor[b][0] = r.base->base.color.x;
        tables.baseColor[b][1] = r.base->base.color.y;
        tables.baseColor[b][2] = r.base->base.color.z;
        tables.baseColor[b][3] = r.base->opacity;
        tables.baseMat[b][0] = r.base->ambient;
        tables.baseMat[b][1] = r.base->diffuse;
        tables.baseMat[b][2] = r.base->specular;
        tables.baseMat[b][3] = r.base->shininess;
        tables.baseInfo[b][0] = static_cast<std::uint32_t>(r.base->mode);
        tables.baseInfo[b][1] = first;
        tables.baseInfo[b][2] = local;
        tables.baseMasks[b][0] = sub;
        tables.baseMasks[b][1] = paint;
    }
    up->updateDynamicBuffer(d->tablesUbo.get(), 0, sizeof tables, &tables);
    const std::uint32_t zeros[4] = {0, 0, 0, 0};
    up->uploadStaticBuffer(d->stats.get(), 0, sizeof zeros, zeros);

    for (std::uint32_t i = 0; i < d->draws.size(); ++i)
        ctx.submit(categories::CsgCollect, i, i);
    ctx.submit(categories::CsgResolveOpaque, 0, kResolveOpaque);
    // The translucent stacks of all bases are one object for ordering: sorted by the mean depth of the base origins.
    double meanDepth = 0.0;
    for (const Resolved& r : bases)
        meanDepth += view.normalizedDepth({r.base->base.worldDouble.at(0, 3), r.base->base.worldDouble.at(1, 3),
                                           r.base->base.worldDouble.at(2, 3)});
    meanDepth /= static_cast<double>(bases.size());
    const CsgBaseItem& first = *bases.front().base;
    const auto layer = first.layerMask ? static_cast<std::uint32_t>(std::countr_zero(first.layerMask)) : 0u;
    ctx.submitTranslucent(sortkey::transparent(layer, first.priority, meanDepth), kResolveBlend);
    d->active = true;
}

void CsgRenderer::render(RenderContext& ctx, const RenderQueue& queue)
{
    rhi::CommandBuffer* cb = ctx.commandBuffer();
    if (!d->active)
        return;
    bool collectBound = false;
    // The collect srb is bound once: rebinding storage buffers between draws makes QRhi record a barrier inside the pass.
    for (const RenderQueueEntry& e : queue.entries()) {
        if (e.payload == kResolveOpaque || e.payload == kResolveBlend) {
            const bool blend = e.payload == kResolveBlend;
            const TranslucentRange& range = ctx.translucentRange();
            if (blend && !range.opaqueDepth)
                continue;
            rhi::ShaderResourceBindings* srb = d->resolveSrbFor(ctx.graphics().rhi(), blend ? range : d->baseRange);
            if (!srb)
                continue;
            cb->setGraphicsPipeline(blend ? d->blendPipeline : d->opaquePipeline);
            const rhi::CommandBuffer::DynamicOffset dyn{
                0, blend ? (range.last ? d->viewStride : d->viewStride * 2) : 0u};
            cb->setShaderResources(srb, 1, &dyn);
            cb->draw(3);
            ctx.countDraw();
            continue;
        }
        const Draw& draw = d->draws[e.payload];
        if (!collectBound) {
            cb->setGraphicsPipeline(d->collectPipeline);
            const rhi::CommandBuffer::DynamicOffset dyn{0, 0};
            cb->setShaderResources(d->collectSrb.get(), 1, &dyn);
            collectBound = true;
        }
        const rhi::CommandBuffer::VertexInput vin(draw.mesh->vertexBuffer.get(), 0);
        cb->setVertexInput(0, 1, &vin, draw.mesh->indexBuffer.get(), 0, rhi::CommandBuffer::IndexUInt32);
        cb->drawIndexed(draw.mesh->indexCount, 1, 0, 0, draw.instance);
        ctx.countDraw();
    }
}

bool CsgRenderer::pick(const RendererPickRequest& request, RendererPickCallback done)
{
    const auto& snaps = request.snapshot.items<CsgSnapshot>();
    if (snaps.empty())
        return false;
    return d->picker.pick(request, snaps.front(), std::move(done));
}

std::uint64_t CsgRenderer::pickMemoryBytes() const { return d->picker.bytes(); }

bool CsgRenderer::pickHits(const RendererPickRequest& request, RendererPickHitsCallback done)
{
    const auto& snaps = request.snapshot.items<CsgSnapshot>();
    if (snaps.empty())
        return false;
    CsgSnapshot snap = snaps.front();
    if (request.query.transparency == PickTransparency::SkipTranslucent)
        std::erase_if(snap.bases, [&](const CsgBaseItem& b) { return b.opacity < request.query.opaqueThreshold; });

    // The resolve shader yields the nearest surface of everything it is given: for several hits, give it one
    // base at a time.
    std::vector<CsgSnapshot> groups;
    if (request.query.maxHits > 1) {
        for (const CsgBaseItem& b : snap.bases)
            groups.push_back({snap.maxLayers, snap.fragmentsPerPixel, {b}});
    } else {
        groups.push_back(std::move(snap));
    }

    struct Gather {
        std::size_t pending = 0;
        std::vector<PickHit> hits;
        RendererPickHitsCallback done;
    };
    auto gather = std::make_shared<Gather>();
    gather->done = std::move(done);
    for (const CsgSnapshot& group : groups) {
        const bool recorded = d->picker.pick(request, group, [gather](std::optional<PickHit> hit) {
            if (hit)
                gather->hits.push_back(std::move(*hit));
            if (--gather->pending == 0)
                gather->done(std::move(gather->hits));
        });
        if (recorded)
            ++gather->pending; // readbacks complete later, never during recording
    }
    return gather->pending > 0;
}

void CsgRenderer::finishFrame(rhi::CommandBuffer* cb)
{
    if (!d->active || !d->gfx)
        return;
    rhi::Device* rhi = d->gfx->rhi();
    if (!rhi->isFeatureSupported(rhi::Feature::ReadBackNonUniformBuffer)) {
        if (!d->readbackWarned)
            d->gfx->log().warning("CsgRenderer: buffer readback is unsupported; overflow cannot be reported");
        d->readbackWarned = true;
        return;
    }
    auto p = std::make_unique<Pending>();
    Pending* raw = p.get();
    Impl* impl = d.get();
    raw->result.completed = [raw, impl] {
        impl->onReadback(raw->result.data);
        raw->done = true;
    };
    rhi::ResourceUpdateBatch* batch = rhi->nextResourceUpdateBatch();
    batch->readBackBuffer(d->stats.get(), 0, 16, &raw->result);
    cb->resourceUpdate(batch);
    d->pending.push_back(std::move(p));
}

void CsgCollectPass::execute(RenderPassContext& ctx)
{
    if (ctx.queueEmpty(categories::CsgCollect))
        return;
    auto scope = ctx.beginRenderPass(m_color, m_depth, LoadOp::Load);
    ctx.drawQueue(categories::CsgCollect);
}

void CsgResolvePass::execute(RenderPassContext& ctx)
{
    if (m_translucent || ctx.queueEmpty(categories::CsgResolveOpaque))
        return;   // translucent stacks are drawn by the engine's translucent passes
    auto scope = ctx.beginRenderPass(m_color, m_depth, LoadOp::Load);
    ctx.drawQueue(categories::CsgResolveOpaque);
}

RenderGraph makeCsgRenderGraph()
{
    RenderGraph g;
    g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
    g.addPass<CsgCollectPass>(g.viewColor(), g.viewDepth());
    g.addPass<CsgResolvePass>(g.viewColor(), g.viewDepth(), false);
    addTranslucentPassesForAllModes(g);
    return g;
}

} // namespace mvx
