// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "VolumePicker.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <string_view>

#include <mvx/graphics/ShaderLoader.hpp>

#include "ShaderRegistration.hpp"
#include "SlabSupport.hpp"

namespace mvx {

namespace {

struct PickUbo {
    float ndcToTex[16];
    float pickNdc[4];
    float encoding[4];
    float params[4];
    float policy[4];
    float extentMm[4];
    float plane[4];
    float dims0[4];
    float cellSize[4];
    float atlasInfo[4];
    float pageInfo[4];
};

/// What turns a picked texture position into a hit (outlives the snapshot).
struct Resolve {
    VolumePickItem item;
    Mat4 texToPatient;
    VolumePickPolicy policy = VolumePickPolicy::Auto;
    int priority = 0;
};

Vec3 transformNormal(const Mat4& inverseModel, const Vec3& n)
{
    return Vec3{inverseModel.at(0, 0) * n.x + inverseModel.at(1, 0) * n.y + inverseModel.at(2, 0) * n.z,
                inverseModel.at(0, 1) * n.x + inverseModel.at(1, 1) * n.y + inverseModel.at(2, 1) * n.z,
                inverseModel.at(0, 2) * n.x + inverseModel.at(1, 2) * n.y + inverseModel.at(2, 2) * n.z};
}

/// The physical value, trilinearly interpolated and clamped to the grid's edge (what the ray samples).
double sampleAt(const ImageVolume& v, const Vec3& ijk)
{
    const VolumeGeometry& g = v.geometry();
    const double at[3]{ijk.x, ijk.y, ijk.z};
    int lo[3], hi[3];
    double f[3];
    for (std::size_t a = 0; a < 3; ++a) {
        const double c = std::clamp(at[a], 0.0, static_cast<double>(g.dims[a] - 1));
        lo[a] = static_cast<int>(c);
        hi[a] = std::min(lo[a] + 1, g.dims[a] - 1);
        f[a] = c - lo[a];
    }
    double sum = 0;
    for (int corner = 0; corner < 8; ++corner) {
        const double w = ((corner & 1) ? f[0] : 1 - f[0]) * ((corner & 2) ? f[1] : 1 - f[1]) *
                         ((corner & 4) ? f[2] : 1 - f[2]);
        sum += w * v.value((corner & 1) ? hi[0] : lo[0], (corner & 2) ? hi[1] : lo[1], (corner & 4) ? hi[2] : lo[2]);
    }
    return sum;
}

/// Central differences one voxel apart (as the DVR shading does, but of the unwindowed values, so that the
/// window does not quantise the direction), as a patient space vector.
Vec3 gradient(const ImageVolume& v, const Vec3& ijk)
{
    const VolumeGeometry& g = v.geometry();
    const double spacing[3]{g.spacing.x, g.spacing.y, g.spacing.z};
    Vec3 out{};
    for (std::size_t a = 0; a < 3; ++a) {
        const Vec3 step{a == 0 ? 1.0 : 0.0, a == 1 ? 1.0 : 0.0, a == 2 ? 1.0 : 0.0};
        const double d = (sampleAt(v, ijk + step) - sampleAt(v, ijk - step)) / (2 * spacing[a]);
        out = out + g.direction[a] * d;
    }
    return out;
}

std::optional<PickHit> resolveHit(const Resolve& r, const Vec3& tex, double texel, int level, const Vec3& eye,
                                  const Vec3& forward, bool orthographic)
{
    const VolumePickItem& item = r.item;
    const Vec3 patient = transformPoint(r.texToPatient, tex);
    PickHit hit;
    hit.entity = item.entity;
    hit.position = transformPoint(item.world, patient);
    hit.priority = r.priority;

    VolumePickDetail d;
    d.volume = item.handle;
    d.brickedVolume = item.bricked;
    d.patientPosition = patient;
    d.policy = r.policy;
    d.resolutionLevel = level;
    const VolumeGeometry& g = item.source ? item.source->geometry() : item.geometry;
    d.voxel = g.patientToVoxel(patient);
    const double voxel[3]{d.voxel.x, d.voxel.y, d.voxel.z};
    for (std::size_t a = 0; a < 3; ++a)
        d.index[a] = std::clamp(static_cast<int>(std::floor(voxel[a] + 0.5)), 0, g.dims[a] - 1);
    if (item.source) {
        d.storedValue = item.source->stored(d.index[0], d.index[1], d.index[2]);
    } else {
        const auto enc = ImageVolume::textureEncodingFor(item.type);
        d.storedValue = texel * enc.scale + enc.offset;
        if (item.type != VoxelType::Float32)
            d.storedValue = std::round(d.storedValue);
    }
    d.value = d.storedValue * item.rescaleSlope + item.rescaleIntercept;

    const auto inverseWorld = inverse(item.world);
    const Vec3 toEye = orthographic ? forward * -1.0 : normalized(eye - hit.position);
    Vec3 normal{};
    if (item.mode == VolumeRenderMode::Slice) {
        hit.surface = PickSurface::VolumeSlice;
        if (inverseWorld)
            normal = transformNormal(*inverseWorld, item.slice.normal);
    } else {
        hit.surface = PickSurface::Volume;
        // MIP has no surface; DVR's is the level set through the sample, facing the lower values.
        if (item.mode == VolumeRenderMode::Dvr && item.source && inverseWorld) {
            const Vec3 grad = gradient(*item.source, d.voxel);
            if (dot(grad, grad) > 1e-12)
                normal = transformNormal(*inverseWorld, grad * -1.0);
        }
    }
    if (dot(normal, normal) > 0.0) {
        normal = normalized(normal);
        hit.normal = dot(normal, toEye) < 0.0 ? normal * -1.0 : normal;
        hit.hasNormal = true;
    }
    hit.detail = d;
    return hit;
}

VolumePickPolicy effectivePolicy(VolumePickPolicy p, VolumeRenderMode mode)
{
    if (p != VolumePickPolicy::Auto)
        return p;
    return mode == VolumeRenderMode::Mip ? VolumePickPolicy::MaxIntensity : VolumePickPolicy::OpacityThreshold;
}

} // namespace

bool VolumePicker::record(const RendererPickRequest& req, const std::vector<VolumePickItem>& items, bool streamed,
                          RendererPickHitsCallback done)
{
    const RenderView& view = req.view;
    if (items.empty() || !req.commandBuffer || !done || !pickPixelInside(view, req.pixel))
        return false;
    GraphicsContext& gfx = req.graphics;
    rhi::Device* rhi = gfx.rhi();
    if (!m_linear) {
        registerVolumeShaders();
        auto vs = loadShader("volume_pick.vert");
        auto fs = loadShader("volume_pick.frag");
        auto fsStreamed = loadShader("volume_pick_streamed.frag");
        if (!vs || !fs || !fsStreamed) {
            gfx.log().error("volume picking: built-in shaders are missing from the build");
            return false;
        }
        m_vs = vs.value();
        m_fs = fs.value();
        m_fsStreamed = fsStreamed.value();
        auto linear = adopt(rhi->newSampler(rhi::Sampler::Linear, rhi::Sampler::Linear, rhi::Sampler::None,
                                            rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
        auto nearest = adopt(rhi->newSampler(rhi::Sampler::Nearest, rhi::Sampler::Nearest, rhi::Sampler::None,
                                             rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
        if (!linear->create() || !nearest->create())
            return false;
        m_linear = std::move(linear);
        m_nearest = std::move(nearest);
    }
    const auto count = static_cast<std::uint32_t>(std::min<std::size_t>(items.size(), 256));
    if (!m_target.ensure(gfx, count, {rhi::Texture::RGBA32F, rhi::Texture::RGBA32F}))
        return false;

    const int align = rhi->ubufAlignment();
    const auto stride = static_cast<std::uint32_t>((sizeof(PickUbo) + align - 1) / align * align);
    rhi::Buffer* ubo = m_ubos.acquire(rhi, stride * count);
    if (!ubo)
        return false;

    rhi::ResourceUpdateBatch* up = rhi->nextResourceUpdateBatch();
    std::vector<Resolve> resolves;
    std::vector<RhiPtr<rhi::ShaderResourceBindings>> srbs;
    std::uint32_t column = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const VolumePickItem& item = items[i];
        const auto texToPatient = inverse(item.geometry.patientToTextureMatrix());
        if (!texToPatient)
            continue;
        const auto worldToTex = inverse(item.world * *texToPatient);
        PickUbo u{};
        if (!worldToTex || !ndcToTexMatrix(view, *worldToTex, u.ndcToTex))
            continue;
        u.pickNdc[0] = static_cast<float>(2.0 * (req.pixel.x() + 0.5) / view.width - 1.0);
        u.pickNdc[1] = static_cast<float>(2.0 * (req.pixel.y() + 0.5) / view.height - 1.0);

        const auto enc = ImageVolume::textureEncodingFor(item.type);
        const double A = enc.scale * item.rescaleSlope;
        const double B = enc.offset * item.rescaleSlope + item.rescaleIntercept;
        const double width = std::max(item.window.high() - item.window.low(), 1e-3);
        u.encoding[0] = static_cast<float>(A / width);
        u.encoding[1] = static_cast<float>((B - item.window.low()) / width);
        u.encoding[2] = static_cast<float>(A);
        u.encoding[3] = static_cast<float>(B);

        const Vec3 ext = item.geometry.extentMm();
        const double minSpacing = std::min({item.geometry.spacing.x, item.geometry.spacing.y, item.geometry.spacing.z});
        double step = item.sampleDistanceMm > 0 ? item.sampleDistanceMm : 0.5 * minSpacing;
        step = std::max(step, length(ext) / 3500.0);
        u.params[0] = static_cast<float>(step);
        u.params[1] = static_cast<float>(minSpacing);
        u.params[2] = item.opacityScale;
        u.params[3] = static_cast<float>(static_cast<int>(item.mode));
        const VolumePickPolicy policy = effectivePolicy(req.query.volume.policy, item.mode);
        u.policy[0] = static_cast<float>(static_cast<int>(policy));
        u.policy[1] = std::clamp(req.query.volume.opacityThreshold, 1e-6f, 1.0f);
        u.policy[2] = static_cast<float>(req.query.volume.intensityThreshold);
        u.extentMm[0] = static_cast<float>(ext.x);
        u.extentMm[1] = static_cast<float>(ext.y);
        u.extentMm[2] = static_cast<float>(ext.z);
        // slice plane in texture space: n_tex = A^T n, dot(n_tex, tex) = dot(n, point - c)
        const Vec3 n = normalized(item.slice.normal);
        const Vec3 c0{texToPatient->at(0, 3), texToPatient->at(1, 3), texToPatient->at(2, 3)};
        const Vec3 nTex = transformNormal(*texToPatient, n);
        u.plane[0] = static_cast<float>(nTex.x);
        u.plane[1] = static_cast<float>(nTex.y);
        u.plane[2] = static_cast<float>(nTex.z);
        u.plane[3] = static_cast<float>(dot(n, item.slice.point - c0));
        for (std::size_t a = 0; a < 3; ++a) {
            u.dims0[a] = static_cast<float>(item.geometry.dims[a]);
            u.cellSize[a] = item.cellSize[a];
            u.atlasInfo[a] = item.atlasSize[a];
            u.pageInfo[a] = item.pageCells[a];
        }
        u.dims0[3] = item.brickSize;
        u.cellSize[3] = item.border;
        u.atlasInfo[3] = item.slotDim;

        // transfer function textures are kept by content, so one is never rewritten while a pick uses it
        const auto* lutBytes = reinterpret_cast<const char*>(item.lut.data());
        const std::size_t hash = std::hash<std::string_view>{}(std::string_view(lutBytes, sizeof(item.lut)));
        rhi::Texture* lut = nullptr;
        for (const auto& [h, t] : m_luts)
            if (h == hash)
                lut = t.get();
        if (!lut) {
            auto t = adopt(rhi->newTexture(rhi::Texture::RGBA8, Size(TransferFunction::kLutSize, 1), 1));
            if (!t->create())
                continue;
            rhi::TextureSubresourceUploadDescription sub(lutBytes, static_cast<std::uint32_t>(sizeof(item.lut)));
            up->uploadTexture(t.get(), rhi::TextureUploadDescription{rhi::TextureUploadEntry(0, 0, sub)});
            lut = t.get();
            if (m_luts.size() >= 32)
                m_luts.erase(m_luts.begin()); // retired; recorded picks keep their Vulkan objects alive
            m_luts.emplace_back(hash, std::move(t));
        }

        const auto f = rhi::ShaderResourceBinding::FragmentStage;
        auto srb = adopt(rhi->newShaderResourceBindings());
        std::vector<rhi::ShaderResourceBinding> list{
            rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(0, f, ubo, sizeof(PickUbo)),
            rhi::ShaderResourceBinding::sampledTexture(1, f, item.texture, m_linear.get()),
            rhi::ShaderResourceBinding::sampledTexture(2, f, lut, m_linear.get())};
        if (streamed)
            list.push_back(rhi::ShaderResourceBinding::sampledTexture(3, f, item.pageTable, m_nearest.get()));
        srb->setBindings(std::move(list));
        if (!srb->create())
            continue;
        up->updateDynamicBuffer(ubo, column * stride, sizeof(u), &u);
        srbs.push_back(std::move(srb)); // released after recording; the device retires them with the frame
        resolves.push_back({item, *texToPatient, policy, 0});
        ++column;
    }
    if (resolves.empty()) {
        req.commandBuffer->resourceUpdate(up);
        return false;
    }

    if (!m_pipeline) {
        auto p = adopt(rhi->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, m_vs}, {rhi::ShaderStage::Fragment, streamed ? m_fsStreamed : m_fs}});
        p->setVertexInputLayout({});
        p->setTargetBlends({rhi::GraphicsPipeline::TargetBlend{}, rhi::GraphicsPipeline::TargetBlend{}});
        p->setShaderResourceBindings(srbs.front().get());
        p->setRenderPassDescriptor(m_target.renderPassDescriptor());
        if (!p->create()) {
            gfx.log().error("volume picking: pipeline creation failed");
            req.commandBuffer->resourceUpdate(up);
            return false;
        }
        m_pipeline = std::move(p);
    }

    rhi::CommandBuffer* cb = req.commandBuffer;
    cb->beginPass(m_target.renderTarget(), rhi::Color::fromRgbF(0, 0, 0, 0), {1.0f, 0}, up);
    cb->setGraphicsPipeline(m_pipeline.get());
    for (std::uint32_t i = 0; i < srbs.size(); ++i) {
        cb->setViewport({static_cast<float>(i), 0, 1, 1});
        cb->setScissor({static_cast<int>(i), 0, 1, 1});
        const rhi::CommandBuffer::DynamicOffset dyn{0, i * stride};
        cb->setShaderResources(srbs[i].get(), 1, &dyn);
        cb->draw(3);
    }
    cb->endPass();

    m_target.readBack(cb, [resolves = std::move(resolves), eye = view.cameraPosition, viewMatrix = view.viewMatrix,
                           ortho = view.projection.at(3, 3) == 1.0, done = std::move(done)](const PickTarget::Texels& t) {
        std::vector<PickHit> hits;
        const Vec3 forward = normalized(Vec3{-viewMatrix.at(2, 0), -viewMatrix.at(2, 1), -viewMatrix.at(2, 2)});
        if (!t.failed) {
            const float* position = t.row<float>(0);
            const float* value = t.row<float>(1);
            for (std::size_t i = 0; i < resolves.size() && i < t.columns; ++i) {
                const float* p = position + 4 * i;
                if (p[3] < 0.5f)
                    continue;
                if (auto hit = resolveHit(resolves[i], {p[0], p[1], p[2]}, value[4 * i],
                                          static_cast<int>(value[4 * i + 1] + 0.5f), eye, forward, ortho))
                    hits.push_back(std::move(*hit));
            }
        }
        done(std::move(hits));
    });
    return true;
}

void VolumePicker::release()
{
    m_pipeline.reset();
    m_luts.clear();
    m_linear.reset();
    m_nearest.reset();
    m_ubos.release();
    m_target.release();
}

std::uint64_t VolumePicker::bytes() const noexcept
{
    return m_target.bytes() + m_ubos.bytes() + m_luts.size() * TransferFunction::kLutSize * 4;
}

} // namespace mvx
