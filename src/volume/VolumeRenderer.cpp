// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/volume/VolumeRenderer.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <functional>
#include <string_view>
#include <unordered_map>

#include <mvx/graphics/ShaderLoader.hpp>
#include "ShaderRegistration.hpp"

namespace mvx {

namespace {

struct VolumeUbo {
    float viewProj[16];
    float texToWorld[16];
    float gradToWorld[16];
    float eyeTex[4];
    float lightDir[4];
    float encoding[4];
    float params[4];
    float extentMm[4];
    float invDims[4];
    float plane[4];
};

struct GpuVolume {
    RhiPtr<rhi::Texture> texture;
    std::shared_ptr<const ImageVolume> effective; ///< what is on the GPU (the source, or a downsampled copy)
    int factor = 1;
    std::uint64_t revision = 0;
    std::uint64_t lastUsed = 0;
    std::int64_t bytes = 0;
};

struct DrawSlot {
    RhiPtr<rhi::Texture> lut;
    std::size_t lutHash = 0;
    RhiPtr<rhi::ShaderResourceBindings> srb;
    const rhi::Texture* boundVolume = nullptr;
    const rhi::Texture* boundLut = nullptr;
    const rhi::Buffer* boundUbo = nullptr;
};

struct PipelineKey {
    bool depthTest;
    int samples;
    rhi::RenderPassDescriptor* rp;
    friend bool operator==(const PipelineKey&, const PipelineKey&) = default;
};
struct PipelineKeyHash {
    std::size_t operator()(const PipelineKey& k) const noexcept
    {
        return std::hash<const void*>{}(k.rp) * 31 + static_cast<std::size_t>(k.samples) * 7 + (k.depthTest ? 1 : 0);
    }
};

struct Draw {
    rhi::GraphicsPipeline* pipeline = nullptr;
    std::size_t slot = 0;
    std::uint32_t dynamicOffset = 0;
};

void copy(float* dst, const Mat4& m)
{
    for (int i = 0; i < 16; ++i)
        dst[i] = static_cast<float>(m.m[static_cast<std::size_t>(i)]);
}

rhi::Texture::Format textureFormat(VoxelType t)
{
    switch (t) {
    case VoxelType::UInt8: return rhi::Texture::R8;
    case VoxelType::Int16:
    case VoxelType::UInt16: return rhi::Texture::R16;
    case VoxelType::Float32: return rhi::Texture::R32F;
    }
    return rhi::Texture::R8;
}

} // namespace

struct VolumeRenderer::Impl {
    std::shared_ptr<IVolumeProvider> provider;
    rhi::Shader vs, fs;
    RhiPtr<rhi::Buffer> ubo;
    RhiPtr<rhi::Sampler> sampler;
    std::uint32_t stride = 0;
    std::uint32_t capacity = 0;
    std::unordered_map<VolumeHandle, GpuVolume> volumes;
    std::vector<DrawSlot> drawSlots;
    std::vector<Draw> draws;
    std::unordered_map<PipelineKey, RhiPtr<rhi::GraphicsPipeline>, PipelineKeyHash> pipelines;
    std::uint64_t uploads = 0;
    int maxDimension = 0;          // 0: device limit
    std::int64_t maxBytes = 0;     // 0: unlimited
    bool ready = false;

    bool growUbo(rhi::Device* rhi, std::uint32_t cap)
    {
        ubo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, stride * cap));
        if (!ubo->create())
            return false;
        capacity = cap;
        return true; // drawSlots notice the new buffer and rebuild their bindings
    }

    /// Smallest downsample factor whose result fits the configured and device limits.
    int factorFor(const GraphicsContext& gfx, const VolumeGeometry& g, std::size_t bpv) const
    {
        int limit = gfx.capabilities().maxTextureSize > 0 ? gfx.capabilities().maxTextureSize : 2048;
        if (maxDimension > 0)
            limit = std::min(limit, maxDimension);
        int f = 1;
        auto fits = [&](int factor) {
            std::int64_t voxels = 1;
            for (int a = 0; a < 3; ++a) {
                const int n = (g.dims[static_cast<std::size_t>(a)] + factor - 1) / factor;
                if (n > limit)
                    return false;
                voxels *= n;
            }
            return maxBytes <= 0 || voxels * static_cast<std::int64_t>(bpv) <= maxBytes;
        };
        while (!fits(f) && f < 64)
            ++f;
        return f;
    }

    GpuVolume* residentVolume(GraphicsContext& gfx, VolumeHandle handle, const std::shared_ptr<const ImageVolume>& source,
                              std::uint64_t revision, std::uint64_t frame, rhi::ResourceUpdateBatch* up)
    {
        auto it = volumes.find(handle);
        if (it != volumes.end() && it->second.revision == revision) {
            it->second.lastUsed = frame;
            return &it->second;
        }
        rhi::Device* rhi = gfx.rhi();
        const rhi::Texture::Format fmt = textureFormat(source->type());
        if (!rhi->isTextureFormatSupported(fmt)) {
            gfx.log().error("VolumeRenderer: the device cannot sample this voxel format");
            return nullptr;
        }

        // Pick a downsample factor from the limits, and retry with a coarser one if the device still refuses.
        int factor = factorFor(gfx, source->geometry(), bytesPerVoxel(source->type()));
        std::shared_ptr<const ImageVolume> vol;
        RhiPtr<rhi::Texture> tex;
        for (;; ++factor) {
            if (factor == 1) {
                vol = source;
            } else {
                auto ds = source->downsampled(factor);
                if (!ds) {
                    gfx.log().error("VolumeRenderer: downsampling failed: " + ds.error().message);
                    return nullptr;
                }
                vol = ds.value();
            }
            const auto& g = vol->geometry();
            tex = adopt(rhi->newTexture(fmt, g.dims[0], g.dims[1], g.dims[2], 1, rhi::Texture::ThreeDimensional));
            if (tex->create())
                break;
            if (factor >= 64) {
                gfx.log().error("VolumeRenderer: 3D texture creation failed");
                return nullptr;
            }
        }
        if (factor > 1) {
            const auto& sg = source->geometry();
            gfx.log().warning("VolumeRenderer: volume " + std::to_string(sg.dims[0]) + "x" + std::to_string(sg.dims[1]) +
                              "x" + std::to_string(sg.dims[2]) + " exceeds the texture limits; rendering a " +
                              std::to_string(factor) + "x downsampled copy");
        }

        // One upload entry per depth slice; Int16 is biased to unsigned so R16 normalises it.
        const auto& g = vol->geometry();
        const std::size_t sliceVoxels = static_cast<std::size_t>(g.dims[0]) * static_cast<std::size_t>(g.dims[1]);
        const std::size_t bpv = bytesPerVoxel(vol->type());
        const auto bytes = vol->bytes();
        rhi::TextureUploadDescription desc;
        std::vector<rhi::TextureUploadEntry> entries;
        entries.reserve(static_cast<std::size_t>(g.dims[2]));
        for (int z = 0; z < g.dims[2]; ++z) {
            const std::byte* src = bytes.data() + static_cast<std::size_t>(z) * sliceVoxels * bpv;
            std::vector<std::uint8_t> slice(reinterpret_cast<const std::uint8_t*>(src),
                                            reinterpret_cast<const std::uint8_t*>(src) + sliceVoxels * bpv);
            if (vol->type() == VoxelType::Int16) {
                auto* p = reinterpret_cast<std::uint16_t*>(slice.data());
                for (std::size_t i = 0; i < sliceVoxels; ++i)
                    p[i] = static_cast<std::uint16_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(p[i])) + 32768);
            }
            entries.emplace_back(z, 0, rhi::TextureSubresourceUploadDescription(std::move(slice)));
        }
        desc.setEntries(entries.cbegin(), entries.cend());
        up->uploadTexture(tex.get(), desc);

        GpuVolume& gv = volumes[handle];
        if (gv.bytes)
            gfx.trackAllocation(-gv.bytes);
        gv.texture = std::move(tex);
        gv.effective = vol;
        gv.factor = factor;
        gv.revision = revision;
        gv.lastUsed = frame;
        gv.bytes = vol->byteSize();
        gfx.trackAllocation(gv.bytes);
        ++uploads;
        return &gv;
    }

    DrawSlot& slotFor(GraphicsContext& gfx, std::size_t index, rhi::Texture* volume)
    {
        rhi::Device* rhi = gfx.rhi();
        if (index >= drawSlots.size())
            drawSlots.resize(index + 1);
        DrawSlot& s = drawSlots[index];
        if (!s.lut) {
            s.lut = adopt(rhi->newTexture(rhi::Texture::RGBA8, Size(TransferFunction::kLutSize, 1), 1));
            s.lut->create();
            s.lutHash = 0;
        }
        if (!s.srb)
            s.srb = adopt(rhi->newShaderResourceBindings());
        if (s.boundVolume != volume || s.boundLut != s.lut.get() || s.boundUbo != ubo.get()) {
            const auto frag = rhi::ShaderResourceBinding::FragmentStage;
            s.srb->setBindings({rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(
                                    0, rhi::ShaderResourceBinding::VertexStage | frag, ubo.get(), sizeof(VolumeUbo)),
                                rhi::ShaderResourceBinding::sampledTexture(1, frag, volume, sampler.get()),
                                rhi::ShaderResourceBinding::sampledTexture(2, frag, s.lut.get(), sampler.get())});
            s.srb->create();
            s.boundVolume = volume;
            s.boundLut = s.lut.get();
            s.boundUbo = ubo.get();
        }
        return s;
    }

    rhi::GraphicsPipeline* pipelineFor(GraphicsContext& gfx, const PipelineKey& key, rhi::ShaderResourceBindings* srb)
    {
        if (auto it = pipelines.find(key); it != pipelines.end())
            return it->second.get();
        auto p = adopt(gfx.rhi()->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, vs}, {rhi::ShaderStage::Fragment, fs}});
        p->setVertexInputLayout({});
        p->setSampleCount(key.samples);
        p->setTopology(rhi::GraphicsPipeline::Triangles);
        p->setCullMode(rhi::GraphicsPipeline::None); // the shader keeps only the entry face
        p->setDepthTest(key.depthTest);
        p->setDepthWrite(false);
        p->setDepthOp(rhi::GraphicsPipeline::LessOrEqual);
        rhi::GraphicsPipeline::TargetBlend blend; // premultiplied alpha
        blend.enable = true;
        blend.srcColor = blend.srcAlpha = rhi::GraphicsPipeline::One;
        blend.dstColor = blend.dstAlpha = rhi::GraphicsPipeline::OneMinusSrcAlpha;
        p->setTargetBlends({blend});
        p->setShaderResourceBindings(srb);
        p->setRenderPassDescriptor(key.rp);
        if (!p->create()) {
            gfx.log().error("VolumeRenderer: graphics pipeline creation failed");
            return nullptr;
        }
        rhi::GraphicsPipeline* raw = p.get();
        pipelines.emplace(key, std::move(p));
        return raw;
    }
};

VolumeRenderer::VolumeRenderer(std::shared_ptr<IVolumeProvider> provider) : d(std::make_unique<Impl>())
{
    d->provider = std::move(provider);
}
VolumeRenderer::~VolumeRenderer() = default;

std::uint64_t VolumeRenderer::textureUploads() const noexcept { return d->uploads; }
std::size_t VolumeRenderer::residentVolumes() const noexcept { return d->volumes.size(); }
void VolumeRenderer::setMaxTextureDimension(int voxels) { d->maxDimension = std::max(voxels, 0); }
void VolumeRenderer::setMaxTextureBytes(std::int64_t bytes) { d->maxBytes = std::max<std::int64_t>(bytes, 0); }
int VolumeRenderer::downsampleFactor(VolumeHandle handle) const
{
    const auto it = d->volumes.find(handle);
    return it == d->volumes.end() ? 0 : it->second.factor;
}

void VolumeRenderer::initialize(GraphicsContext& gfx)
{
    registerVolumeShaders();
    auto vs = loadShader("volume.vert");
    auto fs = loadShader("volume.frag");
    if (!vs || !fs) {
        gfx.log().error("VolumeRenderer: built-in shaders are missing from the build");
        return;
    }
    d->vs = vs.value();
    d->fs = fs.value();
    rhi::Device* rhi = gfx.rhi();
    const int align = rhi->ubufAlignment();
    d->stride = static_cast<std::uint32_t>((sizeof(VolumeUbo) + align - 1) / align * align);
    d->sampler = adopt(rhi->newSampler(rhi::Sampler::Linear, rhi::Sampler::Linear, rhi::Sampler::None,
                                       rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
    if (!d->sampler->create())
        return;
    d->ready = d->growUbo(rhi, 8);
}

void VolumeRenderer::releaseResources(GraphicsContext& gfx)
{
    for (auto& [h, v] : d->volumes)
        gfx.trackAllocation(-v.bytes);
    d->volumes.clear();
    d->pipelines.clear();
    d->drawSlots.clear();
    d->draws.clear();
    d->sampler.reset();
    d->ubo.reset();
    d->ready = false;
}

void VolumeRenderer::prepare(const RenderScene& scene, FramePrepareContext& ctx)
{
    d->draws.clear();
    if (!d->ready || !d->provider)
        return;
    const auto& items = scene.items<VolumeItem>();
    GraphicsContext& gfx = ctx.graphics();
    const RenderView& view = ctx.view();
    const std::uint64_t frame = ctx.frameIndex();

    // evict volumes that have not been drawn for a long time (removed or hidden)
    for (auto it = d->volumes.begin(); it != d->volumes.end();) {
        if (frame > it->second.lastUsed + 600) {
            gfx.trackAllocation(-it->second.bytes);
            it = d->volumes.erase(it);
        } else {
            ++it;
        }
    }

    std::vector<const VolumeItem*> eligible;
    for (const VolumeItem& item : items)
        if ((item.layerMask & view.layerMask) != 0)
            eligible.push_back(&item);
    if (eligible.empty())
        return;
    if (eligible.size() > d->capacity &&
        !d->growUbo(gfx.rhi(), static_cast<std::uint32_t>(std::max<std::size_t>(eligible.size(), d->capacity * 2)))) {
        gfx.log().error("VolumeRenderer: cannot grow the uniform buffer");
        return;
    }

    rhi::ResourceUpdateBatch* up = ctx.updates();
    for (const VolumeItem* item : eligible) {
        const auto vol = d->provider->volume(item->volume);
        if (!vol)
            continue;
        GpuVolume* gv = d->residentVolume(gfx, item->volume, vol, d->provider->revision(item->volume), frame, up);
        if (!gv)
            continue;

        const ImageVolume& gpuVol = *gv->effective; // possibly a downsampled copy of `vol`
        const VolumeGeometry& g = gpuVol.geometry();
        const auto texToPatient = inverse(g.patientToTextureMatrix());
        if (!texToPatient)
            continue;
        const Mat4 texToWorld = item->world * *texToPatient;
        const auto worldToTex = inverse(texToWorld);
        if (!worldToTex)
            continue; // degenerate entity transform

        const std::size_t drawIndex = d->draws.size();
        DrawSlot& slot = d->slotFor(gfx, drawIndex, gv->texture.get());

        // transfer function
        const auto* lutBytes = reinterpret_cast<const char*>(item->lut.data());
        const std::size_t lutSize = sizeof(item->lut);
        const std::size_t hash = std::hash<std::string_view>{}(std::string_view(lutBytes, lutSize));
        if (hash != slot.lutHash) {
            rhi::TextureSubresourceUploadDescription sub(lutBytes, static_cast<std::uint32_t>(lutSize));
            up->uploadTexture(slot.lut.get(), rhi::TextureUploadDescription{rhi::TextureUploadEntry(0, 0, sub)});
            slot.lutHash = hash;
        }

        const Vec3 eyeTex = transformPoint(*worldToTex, view.cameraPosition);
        const double margin = 1e-4;
        const bool inside = eyeTex.x > margin && eyeTex.x < 1 - margin && eyeTex.y > margin && eyeTex.y < 1 - margin &&
                            eyeTex.z > margin && eyeTex.z < 1 - margin;

        const auto enc = gpuVol.textureEncoding();
        const double A = enc.scale * gpuVol.rescaleSlope();
        const double B = enc.offset * gpuVol.rescaleSlope() + gpuVol.rescaleIntercept();
        const double low = item->window.low();
        const double width = std::max(item->window.high() - low, 1e-3);

        const Vec3 ext = g.extentMm();
        const double minSpacing = std::min({g.spacing.x, g.spacing.y, g.spacing.z});
        double step = item->sampleDistanceMm > 0 ? item->sampleDistanceMm : 0.5 * minSpacing;
        step = std::max(step, length(ext) / 3500.0); // bounded ray length in the shader loop

        VolumeUbo u{};
        std::memcpy(u.viewProj, view.viewProjection.m.data(), sizeof(u.viewProj));
        copy(u.texToWorld, texToWorld);
        Mat4 grad; // inverse transpose of the linear part of texToWorld
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                grad.at(r, c) = worldToTex->at(c, r);
        copy(u.gradToWorld, grad);
        u.eyeTex[0] = static_cast<float>(eyeTex.x);
        u.eyeTex[1] = static_cast<float>(eyeTex.y);
        u.eyeTex[2] = static_cast<float>(eyeTex.z);
        u.eyeTex[3] = inside ? 1.0f : 0.0f;
        u.lightDir[0] = view.lighting.directionToLight.x;
        u.lightDir[1] = view.lighting.directionToLight.y;
        u.lightDir[2] = view.lighting.directionToLight.z;
        u.encoding[0] = static_cast<float>(A / width);
        u.encoding[1] = static_cast<float>((B - low) / width);
        u.params[0] = static_cast<float>(step);
        u.params[1] = static_cast<float>(minSpacing);
        u.params[2] = item->opacityScale;
        u.params[3] = static_cast<float>(static_cast<int>(item->mode));
        u.extentMm[0] = static_cast<float>(ext.x);
        u.extentMm[1] = static_cast<float>(ext.y);
        u.extentMm[2] = static_cast<float>(ext.z);
        u.invDims[0] = 1.0f / g.dims[0];
        u.invDims[1] = 1.0f / g.dims[1];
        u.invDims[2] = 1.0f / g.dims[2];
        u.invDims[3] = item->shaded ? 1.0f : 0.0f;
        // slice plane in texture space: n_tex = A^T n, dot(n_tex, tex) = dot(n, point - c)
        const Vec3 n = normalized(item->slice.normal);
        const Vec3 c0{texToPatient->at(0, 3), texToPatient->at(1, 3), texToPatient->at(2, 3)};
        Vec3 nTex;
        nTex.x = texToPatient->at(0, 0) * n.x + texToPatient->at(1, 0) * n.y + texToPatient->at(2, 0) * n.z;
        nTex.y = texToPatient->at(0, 1) * n.x + texToPatient->at(1, 1) * n.y + texToPatient->at(2, 1) * n.z;
        nTex.z = texToPatient->at(0, 2) * n.x + texToPatient->at(1, 2) * n.y + texToPatient->at(2, 2) * n.z;
        u.plane[0] = static_cast<float>(nTex.x);
        u.plane[1] = static_cast<float>(nTex.y);
        u.plane[2] = static_cast<float>(nTex.z);
        u.plane[3] = static_cast<float>(dot(n, item->slice.point - c0));

        const std::uint32_t offset = static_cast<std::uint32_t>(drawIndex) * d->stride;
        up->updateDynamicBuffer(d->ubo.get(), offset, sizeof(VolumeUbo), &u);

        const PipelineKey key{!inside, ctx.sampleCount(), ctx.renderPassDescriptor()};
        rhi::GraphicsPipeline* pipeline = d->pipelineFor(gfx, key, slot.srb.get());
        if (!pipeline)
            continue;
        d->draws.push_back({pipeline, drawIndex, offset});

        const Vec3 centreWorld = transformPoint(texToWorld, {0.5, 0.5, 0.5});
        const std::uint32_t layer =
            item->layerMask ? static_cast<std::uint32_t>(std::countr_zero(item->layerMask)) : 0u;
        ctx.submit(categories::Transparent,
                   sortkey::transparent(layer, item->priority, view.normalizedDepth(centreWorld)),
                   static_cast<std::uint32_t>(drawIndex));
    }
}

void VolumeRenderer::render(RenderContext& ctx, const RenderQueue& queue)
{
    rhi::CommandBuffer* cb = ctx.commandBuffer();
    rhi::GraphicsPipeline* bound = nullptr;
    for (const RenderQueueEntry& e : queue.entries()) {
        const Draw& draw = d->draws[e.payload];
        if (draw.pipeline != bound) {
            cb->setGraphicsPipeline(draw.pipeline);
            bound = draw.pipeline;
        }
        const rhi::CommandBuffer::DynamicOffset dyn{0, draw.dynamicOffset};
        cb->setShaderResources(d->drawSlots[draw.slot].srb.get(), 1, &dyn);
        cb->draw(36);
        ctx.countDraw();
    }
}

} // namespace mvx
