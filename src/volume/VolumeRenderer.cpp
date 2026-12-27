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
#include <map>
#include <string_view>
#include <unordered_map>

#include <mvx/graphics/ShaderLoader.hpp>
#include "ShaderRegistration.hpp"
#include "SlabSupport.hpp"
#include "VolumePicker.hpp"
#include "VolumeTextureCache.hpp"

namespace mvx {

namespace {

struct VolumeUbo {
    float viewProj[16];
    float texToWorld[16];
    float gradToWorld[16];
    float ndcToTex[16];
    float eyeTex[4];
    float lightDir[4];
    float encoding[4];
    float params[4];
    float extentMm[4];
    float invDims[4];
    float plane[4];
    float viewport[4];
};

/// What this view holds of the device-wide texture cache (see VolumeTextureCache).
struct GpuVolume {
    std::shared_ptr<SharedGpuVolume> shared;
    std::uint64_t lastUsed = 0;
};

struct DrawSlot {
    RhiPtr<rhi::Texture> lut;
    std::size_t lutHash = 0;
    /// Bindings per depth interval (the volume, LUT and uniforms are the same in all of them).
    std::map<SlabBindingKey, RhiPtr<rhi::ShaderResourceBindings>> srbs;
    const rhi::Texture* boundVolume = nullptr;
    const rhi::Texture* boundLut = nullptr;
    const rhi::Buffer* boundUbo = nullptr;
};

struct PipelineKey {
    bool oit;
    bool abuffer;
    int samples;
    rhi::RenderPassDescriptor* rp;
    friend bool operator==(const PipelineKey&, const PipelineKey&) = default;
};
struct PipelineKeyHash {
    std::size_t operator()(const PipelineKey& k) const noexcept
    {
        return std::hash<const void*>{}(k.rp) * 31 + static_cast<std::size_t>(k.samples) * 7 + (k.oit ? 1 : 0) + (k.abuffer ? 2 : 0);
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

} // namespace

struct VolumeRenderer::Impl {
    std::shared_ptr<IVolumeProvider> provider;
    rhi::Shader vs, fs, fsOit, fsABuffer;
    RhiPtr<rhi::Buffer> ubo;
    SlabFlags flags;
    RhiPtr<rhi::Sampler> sampler, depthSampler;
    std::uint32_t stride = 0;
    std::uint32_t capacity = 0;
    std::unordered_map<VolumeHandle, GpuVolume> volumes;   // pins on entries of the shared cache
    std::shared_ptr<VolumeTextureCache> cache;
    std::vector<DrawSlot> drawSlots;
    std::vector<Draw> draws;
    std::unordered_map<PipelineKey, RhiPtr<rhi::GraphicsPipeline>, PipelineKeyHash> pipelines;
    std::uint64_t uploads = 0;
    int maxDimension = 0;          // 0: device limit
    std::int64_t maxBytes = 0;     // 0: unlimited
    bool ready = false;
    VolumePicker picker;

    bool growUbo(rhi::Device* rhi, std::uint32_t cap)
    {
        ubo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, stride * cap));
        if (!ubo->create())
            return false;
        capacity = cap;
        return true; // drawSlots notice the new buffer and rebuild their bindings
    }

    /// The resident texture of `handle` at `revision`, from this view's pins or the device-wide cache (which
    /// uploads it through `up` when no view has yet). nullptr when it cannot be used in this frame.
    SharedGpuVolume* residentVolume(GraphicsContext& gfx, FramePrepareContext& ctx, VolumeHandle handle,
                                    const std::shared_ptr<const ImageVolume>& source, std::uint64_t revision,
                                    std::uint64_t frame)
    {
        GpuVolume& pin = volumes[handle];
        if (!pin.shared || pin.shared->revision != revision) {
            if (!cache) {
                volumes.erase(handle);
                return nullptr;
            }
            auto got = cache->acquire(gfx, provider, handle, source, revision, maxDimension, maxBytes, ctx.updates());
            if (!got.volume) {
                volumes.erase(handle);
                return nullptr;
            }
            if (got.uploaded)
                ++uploads;
            pin.shared = std::move(got.volume);
        }
        pin.lastUsed = frame;
        if (!gfx.rhi()->isAvailable(pin.shared->uploadStamp)) { // another view's upload is not ordered before this frame
            ctx.requestRedraw();
            return nullptr;
        }
        return pin.shared.get();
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
        if (s.boundVolume != volume || s.boundLut != s.lut.get() || s.boundUbo != ubo.get()) {
            s.srbs.clear();
            s.boundVolume = volume;
            s.boundLut = s.lut.get();
            s.boundUbo = ubo.get();
        }
        return s;
    }

    /// Bindings of a draw slot for the depth interval `range`; created on first use.
    rhi::ShaderResourceBindings* srbFor(rhi::Device* rhi, DrawSlot& s, const TranslucentRange& range)
    {
        const SlabBindingKey key = slabKey(range, flags);
        if (auto it = s.srbs.find(key); it != s.srbs.end())
            return it->second.get();
        const auto vert = rhi::ShaderResourceBinding::VertexStage;
        const auto frag = rhi::ShaderResourceBinding::FragmentStage;
        auto srb = adopt(rhi->newShaderResourceBindings());
        std::vector<rhi::ShaderResourceBinding> bindings{
            rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(0, vert | frag, ubo.get(), sizeof(VolumeUbo)),
            rhi::ShaderResourceBinding::sampledTexture(1, frag, const_cast<rhi::Texture*>(s.boundVolume), sampler.get()),
            rhi::ShaderResourceBinding::sampledTexture(2, frag, const_cast<rhi::Texture*>(s.boundLut), sampler.get()),
            rhi::ShaderResourceBinding::sampledTexture(8, frag, const_cast<rhi::Texture*>(key.opaque), depthSampler.get()),
            rhi::ShaderResourceBinding::sampledTexture(9, frag, const_cast<rhi::Texture*>(key.nearDepth), depthSampler.get()),
            rhi::ShaderResourceBinding::sampledTexture(10, frag, const_cast<rhi::Texture*>(key.farDepth), depthSampler.get()),
            rhi::ShaderResourceBinding::uniformBuffer(11, frag, const_cast<rhi::Buffer*>(key.flags))};
        appendABufferBindings(bindings, key);   // A-buffer lists (TransparencyMode::ABuffer)
        srb->setBindings(std::move(bindings));
        if (!srb->create())
            return nullptr;
        if (s.srbs.size() > 64)
            s.srbs.clear();   // entries of recreated depth textures are never hit again
        return s.srbs.emplace(key, std::move(srb)).first->second.get();
    }

    rhi::GraphicsPipeline* pipelineFor(GraphicsContext& gfx, const PipelineKey& key, rhi::ShaderResourceBindings* srb)
    {
        if (auto it = pipelines.find(key); it != pipelines.end())
            return it->second.get();
        auto p = adopt(gfx.rhi()->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, vs}, {rhi::ShaderStage::Fragment, key.abuffer ? fsABuffer : key.oit ? fsOit : fs}});
        p->setVertexInputLayout({});
        p->setSampleCount(key.samples);
        p->setTopology(rhi::GraphicsPipeline::Triangles);
        p->setCullMode(rhi::GraphicsPipeline::None); // the shader keeps only the fragment of the exit face
        p->setDepthTest(false);                       // occlusion is done in the shader (opaque depth copy)
        p->setDepthWrite(false);
        if (key.abuffer) {
            // the shader appends to the A-buffer; nothing reaches the colour attachment
            rhi::GraphicsPipeline::TargetBlend noColor;
            noColor.colorWrite = rhi::GraphicsPipeline::ColorMask(0);
            p->setTargetBlends({noColor});
        } else if (key.oit) {
            // weighted blended OIT: accumulation is additive; coverage: c' = a + c * (1 - a)
            rhi::GraphicsPipeline::TargetBlend accum, coverage;
            accum.enable = true;
            accum.srcColor = accum.srcAlpha = rhi::GraphicsPipeline::One;
            accum.dstColor = accum.dstAlpha = rhi::GraphicsPipeline::One;
            coverage.enable = true;
            coverage.srcColor = coverage.srcAlpha = rhi::GraphicsPipeline::One;
            coverage.dstColor = coverage.dstAlpha = rhi::GraphicsPipeline::OneMinusSrcAlpha;
            p->setTargetBlends({accum, coverage});
        } else {
            rhi::GraphicsPipeline::TargetBlend blend; // premultiplied alpha
            blend.enable = true;
            blend.srcColor = blend.srcAlpha = rhi::GraphicsPipeline::One;
            blend.dstColor = blend.dstAlpha = rhi::GraphicsPipeline::OneMinusSrcAlpha;
            p->setTargetBlends({blend});
        }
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
    return it == d->volumes.end() ? 0 : it->second.shared->factor;
}

void VolumeRenderer::initialize(GraphicsContext& gfx)
{
    registerVolumeShaders();
    auto vs = loadShader("volume.vert");
    auto fs = loadShader("volume.frag");
    auto fsOit = loadShader("volume_oit.frag");
    auto fsABuffer = loadShader("volume_abuffer.frag");
    if (!vs || !fs || !fsOit || !fsABuffer) {
        gfx.log().error("VolumeRenderer: built-in shaders are missing from the build");
        return;
    }
    d->vs = vs.value();
    d->fs = fs.value();
    d->fsOit = fsOit.value();
    d->fsABuffer = fsABuffer.value();
    rhi::Device* rhi = gfx.rhi();
    const int align = rhi->ubufAlignment();
    d->stride = static_cast<std::uint32_t>((sizeof(VolumeUbo) + align - 1) / align * align);
    d->sampler = adopt(rhi->newSampler(rhi::Sampler::Linear, rhi::Sampler::Linear, rhi::Sampler::None,
                                       rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
    d->depthSampler = adopt(rhi->newSampler(rhi::Sampler::Nearest, rhi::Sampler::Nearest, rhi::Sampler::None,
                                            rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
    if (!d->sampler->create() || !d->depthSampler->create() || !d->flags.create(rhi))
        return;
    d->cache = gfx.sharedResources()->acquire<VolumeTextureCache>(
        nullptr, [] { return std::make_shared<VolumeTextureCache>(); });
    d->ready = d->growUbo(rhi, 8);
}

void VolumeRenderer::releaseResources(GraphicsContext& gfx)
{
    (void)gfx;
    d->picker.release();
    d->volumes.clear();   // drops this view's pins; the texture is freed with the last view that holds it
    d->cache.reset();
    d->pipelines.clear();
    d->drawSlots.clear();
    d->draws.clear();
    d->sampler.reset();
    d->depthSampler.reset();
    d->flags.reset();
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
    d->flags.update(up);
    rhi::Texture* opaqueDepth = ctx.opaqueDepthTexture();
    TranslucentRange baseRange;
    baseRange.opaqueDepth = opaqueDepth;
    baseRange.aBuffer = ctx.aBuffer();
    for (const VolumeItem* item : eligible) {
        const auto vol = d->provider->volume(item->volume);
        if (!vol)
            continue;
        SharedGpuVolume* gv = d->residentVolume(gfx, ctx, item->volume, vol, d->provider->revision(item->volume), frame);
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
        if (!ndcToTexMatrix(view, *worldToTex, u.ndcToTex))
            continue; // degenerate camera
        u.viewport[0] = static_cast<float>(view.width);
        u.viewport[1] = static_cast<float>(view.height);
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

        const bool oit = ctx.transparencyMode() == TransparencyMode::WeightedBlended;
        const bool abuffer = ctx.transparencyMode() == TransparencyMode::ABuffer;
        const PipelineKey key{oit, abuffer, oit ? 1 : ctx.sampleCount(), ctx.translucentRenderPassDescriptor()};
        rhi::ShaderResourceBindings* layoutSrb = d->srbFor(gfx.rhi(), slot, baseRange);
        rhi::GraphicsPipeline* pipeline = layoutSrb ? d->pipelineFor(gfx, key, layoutSrb) : nullptr;
        if (!pipeline)
            continue;
        d->draws.push_back({pipeline, drawIndex, offset});

        const Vec3 centreWorld = transformPoint(texToWorld, {0.5, 0.5, 0.5});
        const std::uint32_t layer =
            item->layerMask ? static_cast<std::uint32_t>(std::countr_zero(item->layerMask)) : 0u;
        ctx.submitTranslucent(sortkey::transparent(layer, item->priority, view.normalizedDepth(centreWorld)),
                              static_cast<std::uint32_t>(drawIndex));
    }
}

void VolumeRenderer::render(RenderContext& ctx, const RenderQueue& queue)
{
    rhi::CommandBuffer* cb = ctx.commandBuffer();
    rhi::GraphicsPipeline* bound = nullptr;
    const TranslucentRange& range = ctx.translucentRange();
    if (!range.opaqueDepth)
        return;
    for (const RenderQueueEntry& e : queue.entries()) {
        const Draw& draw = d->draws[e.payload];
        rhi::ShaderResourceBindings* srb = d->srbFor(ctx.graphics().rhi(), d->drawSlots[draw.slot], range);
        if (!srb)
            continue;
        if (draw.pipeline != bound) {
            cb->setGraphicsPipeline(draw.pipeline);
            bound = draw.pipeline;
        }
        const rhi::CommandBuffer::DynamicOffset dyn{0, draw.dynamicOffset};
        cb->setShaderResources(srb, 1, &dyn);
        cb->draw(36);
        ctx.countDraw();
    }
}

std::uint64_t VolumeRenderer::pickMemoryBytes() const { return d->picker.bytes(); }

bool VolumeRenderer::pickHits(const RendererPickRequest& req, RendererPickHitsCallback done)
{
    if (!d->ready || !d->provider || !pickPixelInside(req.view, req.pixel))
        return false;
    GraphicsContext& gfx = req.graphics;
    rhi::ResourceUpdateBatch* up = gfx.rhi()->nextResourceUpdateBatch();
    std::vector<VolumePickItem> items;
    for (const VolumeItem& v : req.snapshot.items<VolumeItem>()) {
        if ((v.layerMask & req.view.layerMask) == 0)
            continue;
        const auto source = d->provider->volume(v.volume);
        if (!source)
            continue;
        // The texture the view shows; uploaded now if the pick comes before the first frame.
        GpuVolume& pin = d->volumes[v.volume];
        if (!pin.shared || pin.shared->revision != d->provider->revision(v.volume)) {
            auto got = d->cache->acquire(gfx, d->provider, v.volume, source, d->provider->revision(v.volume),
                                         d->maxDimension, d->maxBytes, up);
            if (!got.volume) {
                d->volumes.erase(v.volume);
                continue;
            }
            if (got.uploaded)
                ++d->uploads;
            pin.shared = std::move(got.volume);
        }
        if (!gfx.rhi()->isAvailable(pin.shared->uploadStamp))
            continue;
        const ImageVolume& gpu = *pin.shared->effective;
        VolumePickItem item;
        item.entity = v.entity;
        item.world = v.world;
        item.mode = v.mode;
        item.window = v.window;
        item.lut = v.lut;
        item.opacityScale = v.opacityScale;
        item.sampleDistanceMm = v.sampleDistanceMm;
        item.slice = v.slice;
        item.geometry = gpu.geometry();
        item.type = gpu.type();
        item.rescaleSlope = gpu.rescaleSlope();
        item.rescaleIntercept = gpu.rescaleIntercept();
        item.texture = pin.shared->texture.get();
        item.handle = v.volume;
        item.source = source;
        items.push_back(std::move(item));
    }
    req.commandBuffer->resourceUpdate(up);
    return d->picker.record(req, items, false, std::move(done));
}

} // namespace mvx
