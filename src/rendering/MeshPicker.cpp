// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/MeshPicker.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>

#include <mvx/graphics/ShaderLoader.hpp>
#include <mvx/rendering/PickSupport.hpp>
#include "ShaderRegistration.hpp"

namespace mvx {

namespace {

struct PickViewUbo {
    float viewProj[16];
    float clip[RenderView::kMaxClipPlanes][4];
    std::int32_t clipCount[4];
};

struct PickObjectUbo {
    float model[16];
    float normalMatrix[16];
    std::uint32_t id[4];
    float params[4];
};

/// What the callback needs of a drawn item (the snapshot may be gone when it runs).
struct PickedItem {
    Entity entity;
    MeshHandle mesh;
    int priority = 0;
    bool overlay = false;
    bool opaque = true;
    Mat4 world;
};

Vec3 unpackNormal(std::uint32_t packed)
{
    auto snorm = [](std::uint32_t v) {
        return std::max(-1.0, static_cast<double>(static_cast<std::int16_t>(v & 0xFFFFu)) / 32767.0);
    };
    Vec3 n{snorm(packed), snorm(packed >> 16), 0.0};
    n.z = 1.0 - std::abs(n.x) - std::abs(n.y);
    if (n.z < 0.0) {
        const double x = (1.0 - std::abs(n.y)) * (n.x >= 0.0 ? 1.0 : -1.0);
        const double y = (1.0 - std::abs(n.x)) * (n.y >= 0.0 ? 1.0 : -1.0);
        n.x = x;
        n.y = y;
    }
    return normalized(n);
}

/// n_local is proportional to M^T n_world (the inverse of the inverse transpose).
Vec3 toLocalNormal(const Mat4& m, const Vec3& n)
{
    return normalized(Vec3{m.at(0, 0) * n.x + m.at(1, 0) * n.y + m.at(2, 0) * n.z,
                           m.at(0, 1) * n.x + m.at(1, 1) * n.y + m.at(2, 1) * n.z,
                           m.at(0, 2) * n.x + m.at(1, 2) * n.y + m.at(2, 2) * n.z});
}

Mat4 transpose(const Mat4& m)
{
    Mat4 t;
    for (std::size_t r = 0; r < 4; ++r)
        for (std::size_t c = 0; c < 4; ++c)
            t.at(int(r), int(c)) = m.at(int(c), int(r));
    return t;
}

double determinant3(const Mat4& m)
{
    return m.at(0, 0) * (m.at(1, 1) * m.at(2, 2) - m.at(1, 2) * m.at(2, 1)) -
           m.at(0, 1) * (m.at(1, 0) * m.at(2, 2) - m.at(1, 2) * m.at(2, 0)) +
           m.at(0, 2) * (m.at(1, 0) * m.at(2, 1) - m.at(1, 1) * m.at(2, 0));
}

const std::vector<rhi::Texture::Format> kFormats{rhi::Texture::RGBA32UI, rhi::Texture::RGBA32F, rhi::Texture::RGBA32F,
                                                 rhi::Texture::RGBA32F};

} // namespace

struct MeshPicker::Impl {
    GraphicsContext* gfx = nullptr;
    rhi::Shader vs, fs;
    PickTarget target;
    PickBufferPool viewUbos, objectUbos;
    using SrbKey = std::tuple<const rhi::Buffer*, const rhi::Buffer*, const rhi::Buffer*, const rhi::Buffer*>;
    std::map<SrbKey, RhiPtr<rhi::ShaderResourceBindings>> srbs;
    RhiPtr<rhi::GraphicsPipeline> culled, twoSided;
    std::uint32_t objectStride = 0;

    /// Bindings of one mesh with the current uniform buffers; rebuilt when one of the buffers was recreated.
    rhi::ShaderResourceBindings* srbFor(const rhi::Buffer* view, const rhi::Buffer* object, const GpuMesh& mesh)
    {
        const SrbKey key{view, object, mesh.vertexBuffer.get(), mesh.indexBuffer.get()};
        if (auto it = srbs.find(key); it != srbs.end() && it->second->isValid())
            return it->second.get();
        if (srbs.size() > 4096)
            srbs.clear(); // entries of evicted meshes are never hit again
        const auto vf = rhi::ShaderResourceBinding::VertexStage | rhi::ShaderResourceBinding::FragmentStage;
        const auto v = rhi::ShaderResourceBinding::VertexStage;
        auto srb = adopt(gfx->rhi()->newShaderResourceBindings());
        srb->setBindings({rhi::ShaderResourceBinding::uniformBuffer(0, vf, const_cast<rhi::Buffer*>(view)),
                          rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(1, vf, const_cast<rhi::Buffer*>(object),
                                                                                     sizeof(PickObjectUbo)),
                          rhi::ShaderResourceBinding::bufferLoad(2, v, mesh.vertexBuffer.get()),
                          rhi::ShaderResourceBinding::bufferLoad(3, v, mesh.indexBuffer.get())});
        if (!srb->create())
            return nullptr;
        return srbs.insert_or_assign(key, std::move(srb)).first->second.get();
    }

    RhiPtr<rhi::GraphicsPipeline> makePipeline(bool doubleSided, rhi::ShaderResourceBindings* layout)
    {
        auto p = adopt(gfx->rhi()->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, vs}, {rhi::ShaderStage::Fragment, fs}});
        p->setVertexInputLayout({});
        p->setTopology(rhi::GraphicsPipeline::Triangles);
        p->setCullMode(doubleSided ? rhi::GraphicsPipeline::None : rhi::GraphicsPipeline::Back);
        p->setFrontFace(rhi::GraphicsPipeline::CCW);
        const rhi::GraphicsPipeline::TargetBlend opaque{}; // blending off, all channels written
        p->setTargetBlends({opaque, opaque, opaque, opaque});
        p->setDepthTest(true);
        p->setDepthWrite(true);
        p->setDepthOp(rhi::GraphicsPipeline::Less);
        p->setShaderResourceBindings(layout);
        p->setRenderPassDescriptor(target.renderPassDescriptor());
        if (!p->create())
            return {};
        return p;
    }
};

MeshPicker::MeshPicker() : d(std::make_unique<Impl>()) {}
MeshPicker::~MeshPicker() = default;

bool MeshPicker::isInitialized() const noexcept { return d->gfx != nullptr; }

Result<void> MeshPicker::initialize(GraphicsContext& gfx)
{
    release();
    registerRenderingShaders();
    auto vs = loadShader("pick.vert");
    auto fs = loadShader("pick.frag");
    if (!vs || !fs)
        return makeError(ErrorCode::ResourceCreationFailed, "pick shaders are missing from the build");
    d->vs = vs.value();
    d->fs = fs.value();
    if (!d->target.ensure(gfx, 1, kFormats))
        return makeError(ErrorCode::ResourceCreationFailed, "pick render target creation failed");
    const int align = gfx.rhi()->ubufAlignment();
    d->objectStride = static_cast<std::uint32_t>((sizeof(PickObjectUbo) + align - 1) / align * align);
    d->gfx = &gfx;
    return {};
}

void MeshPicker::release()
{
    d->culled.reset();
    d->twoSided.reset();
    d->srbs.clear();
    d->viewUbos.release();
    d->objectUbos.release();
    d->target.release();
    d->gfx = nullptr;
}

std::uint64_t MeshPicker::memoryBytes() const noexcept
{
    return d->target.bytes() + d->viewUbos.bytes() + d->objectUbos.bytes();
}

Result<void> MeshPicker::record(GpuMeshCache& meshes, const SceneRenderData& snapshot, const RenderView& view,
                                Point pixel, rhi::CommandBuffer* cb, Callback done)
{
    if (!done)
        return makeError(ErrorCode::InvalidArgument, "pick needs a command buffer and a callback");
    PickQuery query;
    return recordHits(meshes, snapshot, view, pixel, query, cb,
                      [done = std::move(done)](std::vector<PickHit> hits, bool) {
                          done(hits.empty() ? std::nullopt : std::optional<PickHit>(std::move(hits.front())));
                      });
}

Result<void> MeshPicker::recordHits(GpuMeshCache& meshes, const SceneRenderData& snapshot, const RenderView& view,
                                    Point pixel, const PickQuery& query, rhi::CommandBuffer* cb, HitsCallback done)
{
    if (!isInitialized())
        return makeError(ErrorCode::NotInitialized, "MeshPicker is not initialized");
    if (!cb || !done)
        return makeError(ErrorCode::InvalidArgument, "pick needs a command buffer and a callback");
    if (!pickPixelInside(view, pixel)) {
        done({}, false); // outside the viewport: nothing there
        return {};
    }

    rhi::Device* rhi = d->gfx->rhi();
    rhi::ResourceUpdateBatch* up = rhi->nextResourceUpdateBatch();
    const std::uint32_t maxHits = std::clamp<std::uint32_t>(query.maxHits, 1u, kMaxPickHits);

    struct Draw {
        const GpuMesh* mesh;
        bool doubleSided;
        std::uint32_t offset;
        std::uint32_t column;
    };
    std::vector<Draw> draws;
    std::vector<PickedItem> items;
    std::vector<PickObjectUbo> objects;
    draws.reserve(snapshot.meshes.size());
    items.reserve(snapshot.meshes.size());
    objects.reserve(snapshot.meshes.size());
    std::uint32_t columns = 1;
    for (const MeshItem& m : snapshot.meshes) {
        if ((m.layerMask & view.layerMask) == 0 || m.opacity <= 0.0f)
            continue;
        const bool opaque = m.opacity >= query.opaqueThreshold;
        if (!opaque && query.transparency == PickTransparency::SkipTranslucent)
            continue;
        const GpuMesh* gm = meshes.acquire(m.mesh, up);
        if (!gm)
            continue;
        const bool overlay = !m.depthTest;
        // Items that compete by depth share a column; a multi-hit query gives every item its own.
        std::uint32_t column;
        if (maxHits > 1)
            column = static_cast<std::uint32_t>(items.size()) % PickTarget::kMaxColumns;
        else
            column = (overlay ? 2u : 0u) + (!opaque && query.transparency == PickTransparency::PreferOpaque ? 1u : 0u);
        columns = std::max(columns, column + 1);

        PickObjectUbo ou{};
        std::memcpy(ou.model, m.world.m.data(), sizeof(ou.model));
        const auto inv = inverse(m.worldDouble);
        const Mat4f nm = toFloat(inv ? transpose(*inv) : Mat4{});
        std::memcpy(ou.normalMatrix, nm.m.data(), sizeof(ou.normalMatrix));
        ou.id[0] = static_cast<std::uint32_t>(items.size() + 1); // 0 = nothing
        ou.params[0] = determinant3(m.worldDouble) < 0.0 ? -1.0f : 1.0f;
        draws.push_back({gm, m.doubleSided, static_cast<std::uint32_t>(objects.size()) * d->objectStride, column});
        objects.push_back(ou);
        items.push_back({m.entity, m.mesh, m.priority, overlay, opaque, m.worldDouble});
    }
    if (draws.empty()) {
        cb->resourceUpdate(up); // meshes may have been uploaded
        done({}, false);
        return {};
    }

    if (!d->target.ensure(*d->gfx, columns, kFormats)) {
        cb->resourceUpdate(up);
        return makeError(ErrorCode::ResourceCreationFailed, "cannot grow the pick target");
    }
    rhi::Buffer* viewUbo = d->viewUbos.acquire(rhi, sizeof(PickViewUbo));
    rhi::Buffer* objectUbo = d->objectUbos.acquire(rhi, static_cast<std::uint32_t>(objects.size()) * d->objectStride);
    if (!viewUbo || !objectUbo) {
        cb->resourceUpdate(up);
        return makeError(ErrorCode::ResourceCreationFailed, "cannot create the pick uniform buffers");
    }

    PickViewUbo vu{};
    const Mat4f cropped = toFloat(pickViewProjection(view, pixel));
    std::memcpy(vu.viewProj, cropped.m.data(), sizeof(vu.viewProj));
    for (int i = 0; i < view.clipPlaneCount; ++i) {
        vu.clip[i][0] = view.clipPlanes[i].normal.x;
        vu.clip[i][1] = view.clipPlanes[i].normal.y;
        vu.clip[i][2] = view.clipPlanes[i].normal.z;
        vu.clip[i][3] = view.clipPlanes[i].offset;
    }
    vu.clipCount[0] = view.clipPlaneCount;
    up->updateDynamicBuffer(viewUbo, 0, sizeof(vu), &vu);
    for (std::size_t i = 0; i < objects.size(); ++i)
        up->updateDynamicBuffer(objectUbo, draws[i].offset, sizeof(PickObjectUbo), &objects[i]);

    // Descriptor sets (and, on first use, the pipelines) before the pass begins.
    std::vector<rhi::ShaderResourceBindings*> bindings;
    bindings.reserve(draws.size());
    for (const Draw& dr : draws)
        bindings.push_back(d->srbFor(viewUbo, objectUbo, *dr.mesh));
    if (!d->culled || !d->twoSided) {
        d->culled = d->makePipeline(false, bindings.front());
        d->twoSided = d->makePipeline(true, bindings.front());
        if (!d->culled || !d->twoSided) {
            d->culled.reset();
            cb->resourceUpdate(up);
            return makeError(ErrorCode::ResourceCreationFailed, "pick pipeline creation failed");
        }
    }

    cb->beginPass(d->target.renderTarget(), rhi::Color::fromRgbF(0, 0, 0, 0), {1.0f, 0}, up);
    rhi::GraphicsPipeline* bound = nullptr;
    for (std::size_t i = 0; i < draws.size(); ++i) {
        const Draw& dr = draws[i];
        if (!bindings[i])
            continue;
        rhi::GraphicsPipeline* p = dr.doubleSided ? d->twoSided.get() : d->culled.get();
        if (p != bound) {
            cb->setGraphicsPipeline(p);
            bound = p;
        }
        cb->setViewport({static_cast<float>(dr.column), 0, 1, 1});
        cb->setScissor({static_cast<int>(dr.column), 0, 1, 1});
        const rhi::CommandBuffer::DynamicOffset dyn{1, dr.offset};
        cb->setShaderResources(bindings[i], 1, &dyn);
        cb->draw(dr.mesh->indexCount);
    }
    cb->endPass();

    d->target.readBack(cb, [items = std::move(items), columns, maxHits,
                            eye = view.cameraPosition, viewMatrix = view.viewMatrix,
                            ortho = view.projection.at(3, 3) == 1.0, done = std::move(done)](const PickTarget::Texels& t) {
        std::vector<PickHit> hits;
        if (t.failed) {
            done(std::move(hits), true);
            return;
        }
        const auto* ids = t.row<std::uint32_t>(0);
        const auto* world = t.row<float>(1);
        const auto* normal = t.row<float>(2);
        const auto* local = t.row<float>(3);
        for (std::uint32_t c = 0; c < std::min(columns, t.columns); ++c) {
            const std::uint32_t id = ids[4 * c];
            if (id == 0 || id > items.size())
                continue;
            const PickedItem& item = items[id - 1];
            const float *w = world + 4 * c, *n = normal + 4 * c, *l = local + 4 * c;
            PickHit hit;
            hit.entity = item.entity;
            hit.position = {w[0], w[1], w[2]};
            hit.normal = normalized(Vec3{n[0], n[1], n[2]});
            hit.hasNormal = true;
            hit.distance = ortho ? -transformPoint(viewMatrix, hit.position).z : length(hit.position - eye);
            hit.layer = item.overlay ? PickPriority::Overlay : PickPriority::Scene;
            hit.priority = item.priority;
            MeshPickDetail detail;
            detail.mesh = item.mesh;
            detail.primitive = ids[4 * c + 1];
            detail.vertex = ids[4 * c + 2];
            detail.faceNormal = unpackNormal(ids[4 * c + 3]);
            detail.barycentric = {w[3], n[3], l[3]};
            detail.localPosition = {l[0], l[1], l[2]};
            detail.localNormal = toLocalNormal(item.world, hit.normal);
            hit.detail = detail;
            hits.push_back(std::move(hit));
        }
        // PreferOpaque: a translucent hit only counts when no opaque one of its class exists.
        if (maxHits == 1 && hits.size() > 1) {
            const auto opaqueOf = [&](const PickHit& h) {
                const auto it = std::find_if(items.begin(), items.end(),
                                             [&](const PickedItem& i) { return i.entity == h.entity; });
                return it != items.end() && it->opaque;
            };
            std::stable_sort(hits.begin(), hits.end(), [&](const PickHit& a, const PickHit& b) {
                if (a.layer != b.layer)
                    return a.layer > b.layer;
                if (opaqueOf(a) != opaqueOf(b))
                    return opaqueOf(a);
                return pickHitBefore(a, b);
            });
        } else {
            std::stable_sort(hits.begin(), hits.end(), pickHitBefore);
        }
        if (hits.size() > maxHits)
            hits.resize(maxHits);
        done(std::move(hits), false);
    });
    return {};
}

} // namespace mvx
