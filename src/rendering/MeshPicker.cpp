// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/MeshPicker.hpp>

#include <cstring>

#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/graphics/ShaderLoader.hpp>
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
    std::int32_t id[4];
};

} // namespace

struct MeshPicker::Impl {
    GraphicsContext* gfx = nullptr;
    rhi::Shader vs, fs;
    RhiPtr<rhi::Texture> color, depth;
    RhiPtr<rhi::RenderPassDescriptor> rpDesc;
    RhiPtr<rhi::TextureRenderTarget> rt;
    RhiPtr<rhi::Buffer> viewUbo, objectUbo;
    RhiPtr<rhi::ShaderResourceBindings> srb;
    RhiPtr<rhi::GraphicsPipeline> culled, twoSided;
    std::uint32_t objectStride = 0;
    std::uint32_t objectCapacity = 0;

    bool rebuildObjectBuffer(std::uint32_t capacity)
    {
        rhi::Device* rhi = gfx->rhi();
        objectUbo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, objectStride * capacity));
        if (!objectUbo->create())
            return false;
        objectCapacity = capacity;
        srb->setBindings({rhi::ShaderResourceBinding::uniformBuffer(0, rhi::ShaderResourceBinding::VertexStage |
                                                                          rhi::ShaderResourceBinding::FragmentStage,
                                                                  viewUbo.get()),
                          rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(
                              1, rhi::ShaderResourceBinding::VertexStage | rhi::ShaderResourceBinding::FragmentStage,
                              objectUbo.get(), sizeof(PickObjectUbo))});
        return srb->create();
    }

    RhiPtr<rhi::GraphicsPipeline> makePipeline(bool doubleSided)
    {
        auto p = adopt(gfx->rhi()->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, vs}, {rhi::ShaderStage::Fragment, fs}});
        rhi::VertexInputLayout layout;
        layout.setBindings({{6 * sizeof(float)}});
        layout.setAttributes({{0, 0, rhi::VertexInputAttribute::Float3, 0}});   // the pick shader only reads positions
        p->setVertexInputLayout(layout);
        p->setTopology(rhi::GraphicsPipeline::Triangles);
        p->setCullMode(doubleSided ? rhi::GraphicsPipeline::None : rhi::GraphicsPipeline::Back);
        p->setFrontFace(rhi::GraphicsPipeline::CCW);
        p->setTargetBlends({rhi::GraphicsPipeline::TargetBlend{}}); // blending off, all channels written
        p->setDepthTest(true);
        p->setDepthWrite(true);
        p->setDepthOp(rhi::GraphicsPipeline::Less);
        p->setShaderResourceBindings(srb.get());
        p->setRenderPassDescriptor(rpDesc.get());
        if (!p->create())
            return {};
        return p;
    }
};

MeshPicker::MeshPicker() : d(std::make_unique<Impl>()) {}
MeshPicker::~MeshPicker() = default;

bool MeshPicker::isInitialized() const noexcept { return d->culled && d->twoSided; }

Result<void> MeshPicker::initialize(GraphicsContext& gfx)
{
    release();
    registerRenderingShaders();
    auto vs = loadShader("pick.vert");
    auto fs = loadShader("pick.frag");
    if (!vs || !fs)
        return makeError(ErrorCode::ResourceCreationFailed, "pick shaders are missing from the build");
    d->gfx = &gfx;
    d->vs = vs.value();
    d->fs = fs.value();

    rhi::Device* rhi = gfx.rhi();
    const Size one(1, 1);
    d->color = adopt(rhi->newTexture(rhi::Texture::RGBA32F, one, 1,
                                     rhi::Texture::RenderTarget | rhi::Texture::UsedAsTransferSource));
    d->depth = adopt(rhi->newTexture(rhi::Texture::D24S8, one, 1, rhi::Texture::RenderTarget));
    if (!d->color->create() || !d->depth->create())
        return makeError(ErrorCode::ResourceCreationFailed, "pick target creation failed");
    rhi::TextureRenderTargetDescription desc{rhi::ColorAttachment(d->color.get())};
    desc.setDepthTexture(d->depth.get());
    d->rt = adopt(rhi->newTextureRenderTarget(desc));
    d->rpDesc = adopt(d->rt->newCompatibleRenderPassDescriptor());
    d->rt->setRenderPassDescriptor(d->rpDesc.get());
    if (!d->rt->create())
        return makeError(ErrorCode::ResourceCreationFailed, "pick render target creation failed");

    const int align = rhi->ubufAlignment();
    d->objectStride = static_cast<std::uint32_t>((sizeof(PickObjectUbo) + align - 1) / align * align);
    d->viewUbo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, sizeof(PickViewUbo)));
    if (!d->viewUbo->create())
        return makeError(ErrorCode::ResourceCreationFailed, "pick uniform buffer creation failed");
    d->srb = adopt(rhi->newShaderResourceBindings());
    if (!d->rebuildObjectBuffer(64))
        return makeError(ErrorCode::ResourceCreationFailed, "pick uniform buffer creation failed");
    d->culled = d->makePipeline(false);
    d->twoSided = d->makePipeline(true);
    if (!d->culled || !d->twoSided)
        return makeError(ErrorCode::ResourceCreationFailed, "pick pipeline creation failed");
    return {};
}

void MeshPicker::release()
{
    d->culled.reset();
    d->twoSided.reset();
    d->srb.reset();
    d->viewUbo.reset();
    d->objectUbo.reset();
    d->rt.reset();
    d->rpDesc.reset();
    d->color.reset();
    d->depth.reset();
    d->objectCapacity = 0;
}

Result<void> MeshPicker::record(GpuMeshCache& meshes, const SceneRenderData& snapshot, const RenderView& view,
                                Point pixel, rhi::CommandBuffer* cb, Callback done)
{
    if (!isInitialized())
        return makeError(ErrorCode::NotInitialized, "MeshPicker is not initialized");
    if (!cb || !done)
        return makeError(ErrorCode::InvalidArgument, "pick needs a command buffer and a callback");
    if (pixel.x() < 0 || pixel.y() < 0 || pixel.x() >= view.width || pixel.y() >= view.height) {
        done(std::nullopt); // outside the viewport: nothing there
        return {};
    }

    rhi::Device* rhi = d->gfx->rhi();
    const std::size_t count = snapshot.meshes.size();
    if (count > d->objectCapacity &&
        !d->rebuildObjectBuffer(static_cast<std::uint32_t>(std::max<std::size_t>(count, d->objectCapacity * 2))))
        return makeError(ErrorCode::ResourceCreationFailed, "cannot grow the pick uniform buffer");

    // Crop the final clip space to the pixel: x' = sx * (x - xc * w), and the same for y.
    const double w = view.width, h = view.height;
    const double xc = 2.0 * (pixel.x() + 0.5) / w - 1.0;
    const double ycRaw = 2.0 * (pixel.y() + 0.5) / h - 1.0; // top-left origin
    const double yc = rhi->isYUpInNDC() ? -ycRaw : ycRaw;
    const double sx = w, sy = h;
    Mat4 crop;
    crop.at(0, 0) = sx;
    crop.at(0, 3) = -sx * xc;
    crop.at(1, 1) = sy;
    crop.at(1, 3) = -sy * yc;
    Mat4 vp;
    for (std::size_t i = 0; i < 16; ++i)
        vp.m[i] = view.viewProjection.m[i];
    const Mat4f cropped = toFloat(crop * vp);

    rhi::ResourceUpdateBatch* up = rhi->nextResourceUpdateBatch();
    PickViewUbo vu{};
    std::memcpy(vu.viewProj, cropped.m.data(), sizeof(vu.viewProj));
    for (int i = 0; i < view.clipPlaneCount; ++i) {
        vu.clip[i][0] = view.clipPlanes[i].normal.x;
        vu.clip[i][1] = view.clipPlanes[i].normal.y;
        vu.clip[i][2] = view.clipPlanes[i].normal.z;
        vu.clip[i][3] = view.clipPlanes[i].offset;
    }
    vu.clipCount[0] = view.clipPlaneCount;
    up->updateDynamicBuffer(d->viewUbo.get(), 0, sizeof(vu), &vu);

    struct Draw {
        const GpuMesh* mesh;
        bool doubleSided;
        std::uint32_t offset;
        std::uint32_t id;
    };
    std::vector<Draw> draws;
    draws.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const MeshItem& m = snapshot.meshes[i];
        if ((m.layerMask & view.layerMask) == 0 || m.opacity <= 0.0f)
            continue;
        const GpuMesh* gm = meshes.acquire(m.mesh, up);
        if (!gm)
            continue;
        const auto id = static_cast<std::uint32_t>(i + 1); // 0 = nothing
        PickObjectUbo ou{};
        std::memcpy(ou.model, m.world.m.data(), sizeof(ou.model));
        ou.id[0] = static_cast<std::int32_t>(id);
        const std::uint32_t offset = static_cast<std::uint32_t>(draws.size()) * d->objectStride;
        up->updateDynamicBuffer(d->objectUbo.get(), offset, sizeof(ou), &ou);
        draws.push_back({gm, m.doubleSided, offset, id});
    }

    cb->beginPass(d->rt.get(), rhi::Color::fromRgbF(0, 0, 0, 0), {1.0f, 0}, up);
    cb->setViewport({0, 0, 1, 1});
    cb->setScissor({0, 0, 1, 1});
    rhi::GraphicsPipeline* bound = nullptr;
    for (const Draw& dr : draws) {
        rhi::GraphicsPipeline* p = dr.doubleSided ? d->twoSided.get() : d->culled.get();
        if (p != bound) {
            cb->setGraphicsPipeline(p);
            bound = p;
        }
        const rhi::CommandBuffer::DynamicOffset dyn{1, dr.offset};
        cb->setShaderResources(d->srb.get(), 1, &dyn);
        const rhi::CommandBuffer::VertexInput vin(dr.mesh->vertexBuffer.get(), 0);
        cb->setVertexInput(0, 1, &vin, dr.mesh->indexBuffer.get(), 0, rhi::CommandBuffer::IndexUInt32);
        cb->drawIndexed(dr.mesh->indexCount);
    }
    cb->endPass();

    // The snapshot's meshes vector is immutable and outlives the frame (the caller holds it);
    // copy the entities anyway so the callback never dangles.
    std::vector<Entity> entities;
    entities.reserve(count);
    for (const MeshItem& m : snapshot.meshes)
        entities.push_back(m.entity);
    rhi::ResourceUpdateBatch* rb = rhi->nextResourceUpdateBatch();
    auto* result = new rhi::ReadbackResult; // freed in the completion callback
    result->completed = [result, entities = std::move(entities), done = std::move(done)] {
        std::optional<PickHit> hit;
        if (result->data.size() >= static_cast<std::size_t>(4 * sizeof(float))) {
            float px[4];
            std::memcpy(px, result->data.data(), sizeof(px));
            const auto id = static_cast<std::uint32_t>(px[3] + 0.5f); // exact: ids stay below 2^24
            if (px[3] > 0.5f && id <= entities.size())
                hit = PickHit{entities[id - 1], Vec3{px[0], px[1], px[2]}};
        }
        delete result;
        done(std::move(hit));
    };
    rb->readBackTexture(rhi::ReadbackDescription(d->color.get()), result);
    cb->resourceUpdate(rb);
    return {};
}

} // namespace mvx
