// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "CsgPicker.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include <mvx/graphics/ShaderLoader.hpp>
#include "ShaderRegistration.hpp"

namespace mvx {

namespace {

constexpr std::uint32_t kSlots = csg::kMaxOperandsPerView;

struct PickViewUbo {
    float viewProj[16];   // cropped to the picked pixel
    float view[16];
    float params[4];      // tolerance abs, tolerance rel, max layers
    std::uint32_t dims[4]; // fragments per pixel, bases
};

struct PickObjectUbo {
    float model[16];
    float normalMatrix[16];
    std::uint32_t ids[4];
};

struct PickTablesUbo {
    float opColor[kSlots][4];
    std::uint32_t opInfo[kSlots][4];
    float baseColor[csg::kMaxBasesPerView][4];
    float baseMat[csg::kMaxBasesPerView][4];
    std::uint32_t baseInfo[csg::kMaxBasesPerView][4];
    std::uint32_t baseMasks[csg::kMaxBasesPerView][4];
};

struct PickResult {
    float normalDepth[4];
    float ndc[4];
    std::uint32_t info[4];
};

Mat4 transposed(const Mat4& m)
{
    Mat4 t;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            t.at(r, c) = m.at(c, r);
    return t;
}

struct Draw {
    const GpuMesh* mesh;
    std::uint32_t instance;
};

} // namespace

struct CsgPicker::Impl {
    GraphicsContext* gfx = nullptr;
    bool failed = false;
    rhi::Shader collectVs, collectFs, resolveVs, resolveFs;
    RhiPtr<rhi::Texture> color;
    RhiPtr<rhi::RenderPassDescriptor> rpDesc;
    RhiPtr<rhi::TextureRenderTarget> rt;
    RhiPtr<rhi::Buffer> viewUbo, objectUbo, tablesUbo, counts, records, result;
    RhiPtr<rhi::ShaderResourceBindings> collectSrb, resolveSrb;
    RhiPtr<rhi::GraphicsPipeline> collect, resolve;

    bool ensure(GraphicsContext& g)
    {
        if (collect && resolve)
            return true;
        if (failed)
            return false;
        failed = true;  // cleared on success; a broken device is not retried every pick
        gfx = &g;
        registerCsgShaders();
        auto cvs = loadShader("csg_pick_collect.vert");
        auto cfs = loadShader("csg_pick_collect.frag");
        auto rvs = loadShader("csg_resolve.vert");
        auto rfs = loadShader("csg_pick_resolve.frag");
        if (!cvs || !cfs || !rvs || !rfs) {
            g.log().error("CsgPicker: built-in shaders are missing from the build");
            return false;
        }
        collectVs = cvs.value();
        collectFs = cfs.value();
        resolveVs = rvs.value();
        resolveFs = rfs.value();

        rhi::Device* rhi = g.rhi();
        color = adopt(rhi->newTexture(rhi::Texture::RGBA8, Size(1, 1), 1, rhi::Texture::RenderTarget));
        if (!color->create())
            return false;
        rhi::TextureRenderTargetDescription desc{rhi::ColorAttachment(color.get())};
        rt = adopt(rhi->newTextureRenderTarget(desc));
        rpDesc = adopt(rt->newCompatibleRenderPassDescriptor());
        rt->setRenderPassDescriptor(rpDesc.get());
        if (!rt->create())
            return false;

        // Static buffers: uploads are ordered with the command buffer, so several picks recorded into one frame
        // cannot overwrite each other's uniforms.
        auto ubo = [&](std::size_t bytes) { return adopt(rhi->newBuffer(rhi::Buffer::Static, rhi::Buffer::UniformBuffer, static_cast<std::uint32_t>(bytes))); };
        auto ssbo = [&](std::size_t bytes) { return adopt(rhi->newBuffer(rhi::Buffer::Static, rhi::Buffer::StorageBuffer, static_cast<std::uint32_t>(bytes))); };
        viewUbo = ubo(sizeof(PickViewUbo));
        objectUbo = ubo(sizeof(PickObjectUbo) * kSlots);
        tablesUbo = ubo(sizeof(PickTablesUbo));
        counts = ssbo(16);
        records = ssbo(static_cast<std::size_t>(csg::kMaxFragmentsPerPixel) * csg::kFragmentRecordBytes);
        result = ssbo(sizeof(PickResult));
        for (rhi::Buffer* b : {viewUbo.get(), objectUbo.get(), tablesUbo.get(), counts.get(), records.get(), result.get()})
            if (!b->create())
                return false;

        const auto vf = rhi::ShaderResourceBinding::VertexStage | rhi::ShaderResourceBinding::FragmentStage;
        const auto f = rhi::ShaderResourceBinding::FragmentStage;
        collectSrb = adopt(rhi->newShaderResourceBindings());
        collectSrb->setBindings({rhi::ShaderResourceBinding::uniformBuffer(0, vf, viewUbo.get()),
                                 rhi::ShaderResourceBinding::uniformBuffer(1, rhi::ShaderResourceBinding::VertexStage, objectUbo.get()),
                                 rhi::ShaderResourceBinding::bufferLoadStore(2, f, counts.get()),
                                 rhi::ShaderResourceBinding::bufferLoadStore(3, f, records.get())});
        resolveSrb = adopt(rhi->newShaderResourceBindings());
        resolveSrb->setBindings({rhi::ShaderResourceBinding::uniformBuffer(0, f, viewUbo.get()),
                                 rhi::ShaderResourceBinding::uniformBuffer(1, f, tablesUbo.get()),
                                 rhi::ShaderResourceBinding::bufferLoadStore(2, f, counts.get()),
                                 rhi::ShaderResourceBinding::bufferLoadStore(3, f, records.get()),
                                 rhi::ShaderResourceBinding::bufferLoadStore(4, f, result.get())});
        if (!collectSrb->create() || !resolveSrb->create())
            return false;

        auto c = adopt(rhi->newGraphicsPipeline());
        c->setShaderStages({{rhi::ShaderStage::Vertex, collectVs}, {rhi::ShaderStage::Fragment, collectFs}});
        rhi::VertexInputLayout layout;
        layout.setBindings({{6 * sizeof(float)}});
        layout.setAttributes({{0, 0, rhi::VertexInputAttribute::Float3, 0},
                              {0, 1, rhi::VertexInputAttribute::Float3, 3 * sizeof(float)}});
        c->setVertexInputLayout(layout);
        c->setTopology(rhi::GraphicsPipeline::Triangles);
        c->setCullMode(rhi::GraphicsPipeline::None);
        c->setDepthTest(false);
        c->setDepthWrite(false);
        rhi::GraphicsPipeline::TargetBlend noColor;
        noColor.colorWrite = rhi::GraphicsPipeline::ColorMask(0);
        c->setTargetBlends({noColor});
        c->setShaderResourceBindings(collectSrb.get());
        c->setRenderPassDescriptor(rpDesc.get());
        if (!c->create()) {
            g.log().error("CsgPicker: collect pipeline creation failed");
            return false;
        }
        auto r = adopt(rhi->newGraphicsPipeline());
        r->setShaderStages({{rhi::ShaderStage::Vertex, resolveVs}, {rhi::ShaderStage::Fragment, resolveFs}});
        r->setVertexInputLayout({});
        r->setTopology(rhi::GraphicsPipeline::Triangles);
        r->setCullMode(rhi::GraphicsPipeline::None);
        r->setDepthTest(false);
        r->setDepthWrite(false);
        r->setTargetBlends({rhi::GraphicsPipeline::TargetBlend{}});
        r->setShaderResourceBindings(resolveSrb.get());
        r->setRenderPassDescriptor(rpDesc.get());
        if (!r->create()) {
            g.log().error("CsgPicker: resolve pipeline creation failed");
            return false;
        }
        collect = std::move(c);
        resolve = std::move(r);
        failed = false;
        return true;
    }
};

CsgPicker::CsgPicker() : d(std::make_unique<Impl>()) {}
CsgPicker::~CsgPicker() = default;

void CsgPicker::release()
{
    d = std::make_unique<Impl>();  // outstanding readbacks own their data; nothing else references the old state
}

std::uint64_t CsgPicker::bytes() const noexcept
{
    std::uint64_t total = 0;
    for (const auto* b : {d->viewUbo.get(), d->objectUbo.get(), d->tablesUbo.get(), d->counts.get(), d->records.get(),
                          d->result.get()})
        if (b)
            total += b->size();
    return total;
}

bool CsgPicker::pick(const RendererPickRequest& req, const CsgSnapshot& snap, RendererPickCallback done)
{
    const RenderView& view = req.view;
    if (!req.commandBuffer || !done || snap.bases.empty() || req.pixel.x() < 0 || req.pixel.y() < 0 ||
        req.pixel.x() >= view.width || req.pixel.y() >= view.height)
        return false;
    GraphicsContext& gfx = req.graphics;
    rhi::Device* rhi = gfx.rhi();
    if (!d->ensure(gfx))
        return false;
    rhi::ResourceUpdateBatch* up = rhi->nextResourceUpdateBatch();

    // Operands in the same order and numbering CsgRenderer::prepare uses.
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
        const GpuMesh* bm = req.meshes.acquire(b.base.mesh, up);
        if (!bm)
            continue;
        Resolved r{&b, bm, {}};
        for (const CsgOperandItem& t : b.tools) {
            const GpuMesh* tm = req.meshes.acquire(t.mesh, up);
            if (tm && operandCount + 1 + static_cast<int>(r.tools.size()) + 1 <= csg::kMaxOperandsPerView)
                r.tools.emplace_back(&t, tm);
        }
        operandCount += 1 + static_cast<int>(r.tools.size());
        bases.push_back(std::move(r));
    }
    if (bases.empty()) {
        up->release();
        return false;
    }

    // Crop the final clip space to the pixel (see MeshPicker::record).
    const double w = view.width, h = view.height;
    const double xc = 2.0 * (req.pixel.x() + 0.5) / w - 1.0;
    const double ycRaw = 2.0 * (req.pixel.y() + 0.5) / h - 1.0;
    const double yc = rhi->isYUpInNDC() ? -ycRaw : ycRaw;
    Mat4 crop;
    crop.at(0, 0) = w;
    crop.at(0, 3) = -w * xc;
    crop.at(1, 1) = h;
    crop.at(1, 3) = -h * yc;
    Mat4 vpd;
    for (std::size_t i = 0; i < 16; ++i)
        vpd.m[i] = view.viewProjection.m[i];
    const Mat4f cropped = toFloat(crop * vpd);

    const int fpp = std::clamp(snap.fragmentsPerPixel, csg::kMinFragmentsPerPixel, csg::kMaxFragmentsPerPixel);
    PickViewUbo vu{};
    std::memcpy(vu.viewProj, cropped.m.data(), sizeof vu.viewProj);
    const Mat4f viewF = toFloat(view.viewMatrix);
    std::memcpy(vu.view, viewF.m.data(), sizeof vu.view);
    vu.params[0] = csg::kDepthToleranceAbs;
    vu.params[1] = csg::kDepthToleranceRel;
    vu.params[2] = static_cast<float>(std::clamp(snap.maxLayers, csg::kMinLayers, csg::kMaxResultSurfaces));
    vu.dims[0] = static_cast<std::uint32_t>(fpp);
    vu.dims[1] = static_cast<std::uint32_t>(bases.size());
    up->uploadStaticBuffer(d->viewUbo.get(), 0, sizeof vu, &vu);

    PickTablesUbo tables{};
    std::vector<PickObjectUbo> objects(kSlots);
    std::vector<Draw> draws;
    std::vector<Entity> baseEntities, operandEntities;
    std::uint32_t globalIndex = 0;
    auto addOperand = [&](const CsgOperandItem& op, std::uint32_t baseIdx, std::uint32_t local, const GpuMesh* mesh) {
        tables.opColor[globalIndex][0] = op.color.x;
        tables.opColor[globalIndex][1] = op.color.y;
        tables.opColor[globalIndex][2] = op.color.z;
        tables.opInfo[globalIndex][0] = static_cast<std::uint32_t>(op.role == CsgRole::Base ? 0 : op.role == CsgRole::Subtract ? 1 : 2);
        tables.opInfo[globalIndex][1] = local;
        tables.opInfo[globalIndex][2] = (op.role == CsgRole::Subtract && op.colorCutFaces ? 1u : 0u) |
                                        (op.role == CsgRole::Paint && op.paintInside ? 2u : 0u);
        PickObjectUbo& ou = objects[globalIndex];
        std::memcpy(ou.model, op.world.m.data(), sizeof ou.model);
        const auto inv = inverse(op.worldDouble);
        const Mat4f nm = toFloat(inv ? transposed(*inv) : Mat4{});
        std::memcpy(ou.normalMatrix, nm.m.data(), sizeof ou.normalMatrix);
        ou.ids[0] = globalIndex;
        ou.ids[1] = baseIdx;
        draws.push_back({mesh, globalIndex});
        operandEntities.push_back(op.entity);
        ++globalIndex;
    };
    for (std::uint32_t b = 0; b < bases.size(); ++b) {
        const Resolved& r = bases[b];
        const std::uint32_t first = globalIndex;
        baseEntities.push_back(r.base->base.entity);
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
    up->uploadStaticBuffer(d->tablesUbo.get(), 0, sizeof tables, &tables);
    up->uploadStaticBuffer(d->objectUbo.get(), 0, static_cast<std::uint32_t>(sizeof(PickObjectUbo) * kSlots), objects.data());
    const std::uint32_t zeros[4] = {0, 0, 0, 0};
    up->uploadStaticBuffer(d->counts.get(), 0, sizeof zeros, zeros);
    const PickResult cleared{};
    up->uploadStaticBuffer(d->result.get(), 0, sizeof cleared, &cleared);

    rhi::CommandBuffer* cb = req.commandBuffer;
    cb->beginPass(d->rt.get(), rhi::Color::fromRgbF(0, 0, 0, 0), {1.0f, 0}, up);
    cb->setViewport({0, 0, 1, 1});
    cb->setScissor({0, 0, 1, 1});
    cb->setGraphicsPipeline(d->collect.get());
    cb->setShaderResources(d->collectSrb.get());
    for (const Draw& dr : draws) {
        const rhi::CommandBuffer::VertexInput vin(dr.mesh->vertexBuffer.get(), 0);
        cb->setVertexInput(0, 1, &vin, dr.mesh->indexBuffer.get(), 0, rhi::CommandBuffer::IndexUInt32);
        cb->drawIndexed(dr.mesh->indexCount, 1, 0, 0, dr.instance);
    }
    cb->endPass();

    cb->beginPass(d->rt.get(), rhi::Color::fromRgbF(0, 0, 0, 0), {1.0f, 0});
    cb->setViewport({0, 0, 1, 1});
    cb->setScissor({0, 0, 1, 1});
    cb->setGraphicsPipeline(d->resolve.get());
    cb->setShaderResources(d->resolveSrb.get());
    cb->draw(3);
    cb->endPass();

    // World point from the view depth: two points on the pixel's ray (any two clip depths strictly inside the view
    // volume) bracket it, and view depth is linear along a ray, for perspective and orthographic cameras.
    Vec3 ray0, ray1;
    double vd0 = 0.0, vd1 = 1.0;
    if (const auto inv = inverse(vpd)) {
        auto unproject = [&](double z) {
            const Vec4 p = *inv * Vec4{xc, yc, z, 1.0};
            return Vec3{p.x / p.w, p.y / p.w, p.z / p.w};
        };
        ray0 = unproject(0.25);
        ray1 = unproject(0.75);
        vd0 = -transformPoint(view.viewMatrix, ray0).z;
        vd1 = -transformPoint(view.viewMatrix, ray1).z;
    }

    rhi::ResourceUpdateBatch* rb = rhi->nextResourceUpdateBatch();
    auto* readback = new rhi::ReadbackResult;  // freed in the completion callback
    readback->completed = [readback, ray0, ray1, vd0, vd1, baseEntities = std::move(baseEntities),
                           operandEntities = std::move(operandEntities), done = std::move(done)] {
        std::optional<PickHit> hit;
        if (readback->data.size() >= sizeof(PickResult)) {
            PickResult r;
            std::memcpy(&r, readback->data.data(), sizeof r);
            if (r.info[0] == 1u && r.info[2] < baseEntities.size()) {
                PickHit h;
                h.entity = baseEntities[r.info[2]];
                const double denom = vd1 - vd0;
                const double t = std::abs(denom) > 1e-12 ? (static_cast<double>(r.normalDepth[3]) - vd0) / denom : 0.0;
                h.position = ray0 + (ray1 - ray0) * t;
                h.normal = normalized(Vec3{r.normalDepth[0], r.normalDepth[1], r.normalDepth[2]});
                h.hasNormal = true;
                h.surface = r.info[1] == 2u ? PickSurface::CsgCutFace
                            : r.info[1] == 3u ? PickSurface::CsgPaintInterior
                                              : PickSurface::CsgBase;
                if (r.info[3] != 0u && r.info[3] <= operandEntities.size())
                    h.tool = operandEntities[r.info[3] - 1u];
                CsgPickDetail detail;
                detail.base = h.entity;
                detail.tool = h.tool;
                // cut and paint-interior surfaces are the tool's mesh, the others the base's
                detail.surfaceOwner = r.info[1] == 1u ? h.entity : h.tool;
                detail.surfaceClass = r.info[1] == 2u   ? CsgSurfaceClass::Cut
                                      : r.info[1] == 3u ? CsgSurfaceClass::PaintInterior
                                      : h.tool.isNull() ? CsgSurfaceClass::Original
                                                        : CsgSurfaceClass::Painted;
                h.detail = detail;
                hit = h;
            }
        }
        delete readback;
        done(std::move(hit));
    };
    rb->readBackBuffer(d->result.get(), 0, sizeof(PickResult), readback);
    cb->resourceUpdate(rb);
    return true;
}

} // namespace mvx
