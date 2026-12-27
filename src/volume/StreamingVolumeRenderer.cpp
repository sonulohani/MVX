// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/volume/StreamingVolumeRenderer.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <string_view>
#include <unordered_map>

#include <mvx/graphics/ShaderLoader.hpp>
#include "ShaderRegistration.hpp"
#include "SlabSupport.hpp"
#include "VolumePicker.hpp"

namespace mvx {

namespace {

struct StreamUbo {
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
    float dims0[4];
    float cellSize[4];
    float atlasInfo[4];
    float pageInfo[4];
};

struct GpuStreamed {
    std::unique_ptr<BrickStreamer> streamer;
    RhiPtr<rhi::Texture> atlas;
    RhiPtr<rhi::Texture> pageTable;
    std::array<int, 3> slotGrid{};
    std::uint64_t serial = 0;       ///< distinguishes this cache from earlier ones that lived at the same address
    std::uint64_t revision = 0;
    std::uint64_t lastUsed = 0;
    std::int64_t bytes = 0;
    std::int64_t cacheBytesAsked = 0;
    int loaderThreadsAsked = 0;
    StreamingStats stats;
};

struct DrawSlot {
    RhiPtr<rhi::Texture> lut;
    std::size_t lutHash = 0;
    /// Bindings per depth interval (the brick cache, LUT and uniforms are the same in all of them).
    std::map<SlabBindingKey, RhiPtr<rhi::ShaderResourceBindings>> srbs;
    const rhi::Texture* boundAtlas = nullptr;
    const rhi::Texture* boundPages = nullptr;
    std::uint64_t boundSerial = 0;
    const rhi::Buffer* boundUbo = nullptr;
    const rhi::Texture* boundLut = nullptr;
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

std::uint64_t mix(std::uint64_t h, std::uint64_t v)
{
    return (h ^ (v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2))) * 1099511628211ull;
}

} // namespace

struct StreamingVolumeRenderer::Impl {
    std::shared_ptr<IBrickedVolumeProvider> provider;
    std::shared_ptr<StreamingControl> control;
    rhi::Shader vs, fs, fsOit, fsABuffer;
    RhiPtr<rhi::Buffer> ubo;
    SlabFlags flags;
    RhiPtr<rhi::Sampler> linear, nearest, depthSampler;
    std::uint32_t stride = 0;
    std::uint32_t capacity = 0;
    std::unordered_map<BrickedVolumeHandle, GpuStreamed> volumes;
    std::vector<DrawSlot> drawSlots;
    std::vector<Draw> draws;
    std::unordered_map<PipelineKey, RhiPtr<rhi::GraphicsPipeline>, PipelineKeyHash> pipelines;
    std::uint64_t nextSerial = 1;
    bool ready = false;
    VolumePicker picker;

    bool growUbo(rhi::Device* rhi, std::uint32_t cap)
    {
        ubo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, stride * cap));
        if (!ubo->create())
            return false;
        capacity = cap;
        return true;
    }

    void destroy(GraphicsContext& gfx, GpuStreamed& v)
    {
        gfx.trackAllocation(-v.bytes);
        v.bytes = 0;
        v.streamer.reset(); // joins the loader threads
    }

    /// Builds the brick cache of a volume: as many slots as `settings.cacheBytes` buys and the device's 3D
    /// texture size allows, plus the page table.
    GpuStreamed* createVolume(GraphicsContext& gfx, BrickedVolumeHandle handle, const std::shared_ptr<IBrickSource>& source,
                              std::uint64_t revision, const StreamingSettings& settings, std::uint64_t frame)
    {
        rhi::Device* rhi = gfx.rhi();
        const BrickedVolumeInfo& info = source->info();
        const rhi::Texture::Format fmt = textureFormat(info.type);
        if (!rhi->isTextureFormatSupported(fmt)) {
            gfx.log().error("StreamingVolumeRenderer: the device cannot sample this voxel format");
            return nullptr;
        }
        auto layout = BrickLayout::create(info.geometry.dims, info.brickSize);
        if (!layout) {
            gfx.log().error("StreamingVolumeRenderer: " + layout.error().message);
            return nullptr;
        }
        const int S = layout.value().slotDim();
        const std::int64_t slotBytes = static_cast<std::int64_t>(layout.value().slotVoxels() * bytesPerVoxel(info.type));
        // 3D textures are limited well below the 2D limit on most devices; 2048 is the common ceiling.
        const int maxTex = std::min(gfx.capabilities().maxTextureSize > 0 ? gfx.capabilities().maxTextureSize : 2048, 2048);
        const int perAxis = std::clamp(maxTex / S, 1, 255);

        // As many slots as the budget buys, in a near-cubic grid (better texture locality than a long strip).
        std::int64_t slotTarget = std::clamp<std::int64_t>(settings.cacheBytes / slotBytes, 4,
                                                           static_cast<std::int64_t>(perAxis) * perAxis * perAxis);
        GpuStreamed v;
        for (;; slotTarget = std::max<std::int64_t>(slotTarget / 2, 1)) {
            int side = std::max(1, static_cast<int>(std::cbrt(static_cast<double>(slotTarget)) + 1e-9));
            side = std::min(side, perAxis);
            v.slotGrid = {side, side, side};
            for (int axis = 0; axis < 3; ++axis) { // grow x, then y, then z while the budget allows
                auto next = v.slotGrid;
                ++next[static_cast<std::size_t>(axis)];
                if (next[static_cast<std::size_t>(axis)] <= perAxis &&
                    static_cast<std::int64_t>(next[0]) * next[1] * next[2] <= slotTarget)
                    v.slotGrid = next;
            }
            v.atlas = adopt(rhi->newTexture(fmt, v.slotGrid[0] * S, v.slotGrid[1] * S, v.slotGrid[2] * S, 1,
                                            rhi::Texture::ThreeDimensional));
            if (v.atlas->create())
                break;
            if (slotTarget <= 1) {
                gfx.log().error("StreamingVolumeRenderer: cannot create the brick cache texture");
                return nullptr;
            }
        }

        StreamerConfig cfg;
        cfg.slotGrid = v.slotGrid;
        cfg.loaderThreads = settings.loaderThreads;
        cfg.uploadsPerUpdate = std::max(settings.uploadsPerFrame, 1);
        cfg.maxPageTableDim = maxTex;
        auto streamer = BrickStreamer::create(source, cfg);
        if (!streamer) {
            gfx.log().error("StreamingVolumeRenderer: " + streamer.error().message);
            return nullptr;
        }
        v.streamer = std::move(streamer).value();

        const auto cells = v.streamer->pageTableDims();
        v.pageTable = adopt(rhi->newTexture(rhi::Texture::RGBA8, cells[0], cells[1], cells[2], 1, rhi::Texture::ThreeDimensional));
        if (!v.pageTable->create()) {
            gfx.log().error("StreamingVolumeRenderer: cannot create the page table texture");
            return nullptr;
        }
        v.serial = nextSerial++;
        v.revision = revision;
        v.lastUsed = frame;
        v.cacheBytesAsked = settings.cacheBytes;
        v.loaderThreadsAsked = settings.loaderThreads;
        v.bytes = static_cast<std::int64_t>(v.slotGrid[0]) * v.slotGrid[1] * v.slotGrid[2] * slotBytes +
                  static_cast<std::int64_t>(cells[0]) * cells[1] * cells[2] * 4;
        gfx.trackAllocation(v.bytes);

        if (auto old = volumes.find(handle); old != volumes.end()) {
            destroy(gfx, old->second);
            volumes.erase(old);
        }
        return &volumes.emplace(handle, std::move(v)).first->second;
    }

    DrawSlot& slotFor(GraphicsContext& gfx, std::size_t index, const GpuStreamed& v)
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
        if (s.boundSerial != v.serial || s.boundLut != s.lut.get() || s.boundUbo != ubo.get() ||
            s.boundAtlas != v.atlas.get() || s.boundPages != v.pageTable.get()) {
            s.srbs.clear();
            s.boundSerial = v.serial;
            s.boundLut = s.lut.get();
            s.boundUbo = ubo.get();
            s.boundAtlas = v.atlas.get();
            s.boundPages = v.pageTable.get();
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
            rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(0, vert | frag, ubo.get(), sizeof(StreamUbo)),
            rhi::ShaderResourceBinding::sampledTexture(1, frag, const_cast<rhi::Texture*>(s.boundAtlas), linear.get()),
            rhi::ShaderResourceBinding::sampledTexture(2, frag, const_cast<rhi::Texture*>(s.boundLut), linear.get()),
            rhi::ShaderResourceBinding::sampledTexture(3, frag, const_cast<rhi::Texture*>(s.boundPages), nearest.get()),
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
            gfx.log().error("StreamingVolumeRenderer: graphics pipeline creation failed");
            return nullptr;
        }
        rhi::GraphicsPipeline* raw = p.get();
        pipelines.emplace(key, std::move(p));
        return raw;
    }

    /// Copies freshly loaded bricks into the atlas (one upload entry per depth slice of a brick).
    static void uploadBricks(GpuStreamed& v, const std::vector<BrickUpload>& bricks, rhi::ResourceUpdateBatch* up)
    {
        if (bricks.empty())
            return;
        const BrickLayout& layout = v.streamer->layout();
        const int S = layout.slotDim();
        const std::size_t bpv = bytesPerVoxel(v.streamer->info().type);
        const std::size_t sliceBytes = static_cast<std::size_t>(S) * static_cast<std::size_t>(S) * bpv;
        const int gx = v.slotGrid[0], gy = v.slotGrid[1];
        std::vector<rhi::TextureUploadEntry> entries;
        entries.reserve(static_cast<std::size_t>(bricks.size()) * static_cast<std::size_t>(S));
        for (const BrickUpload& b : bricks) {
            const int sx = b.slot % gx, sy = (b.slot / gx) % gy, sz = b.slot / (gx * gy);
            for (int z = 0; z < S; ++z) {
                rhi::TextureSubresourceUploadDescription sub(
                    b.data.data() + static_cast<std::size_t>(z) * sliceBytes, static_cast<std::uint32_t>(sliceBytes));
                sub.setSourceSize(Size(S, S));
                sub.setDestinationTopLeft(Point(sx * S, sy * S));
                entries.emplace_back(sz * S + z, 0, std::move(sub));
            }
        }
        rhi::TextureUploadDescription desc;
        desc.setEntries(entries.cbegin(), entries.cend());
        up->uploadTexture(v.atlas.get(), desc);
    }

    static void uploadPageTable(GpuStreamed& v, rhi::ResourceUpdateBatch* up)
    {
        const auto dirty = v.streamer->takeDirtySlices();
        if (!dirty)
            return;
        const auto cells = v.streamer->pageTableDims();
        const auto table = v.streamer->pageTable();
        const std::size_t sliceBytes = static_cast<std::size_t>(cells[0]) * static_cast<std::size_t>(cells[1]) * 4;
        std::vector<rhi::TextureUploadEntry> entries;
        for (int z = dirty->first; z <= dirty->second; ++z) {
            rhi::TextureSubresourceUploadDescription sub(
                table.data() + static_cast<std::size_t>(z) * sliceBytes, static_cast<std::uint32_t>(sliceBytes));
            sub.setSourceSize(Size(cells[0], cells[1]));
            entries.emplace_back(z, 0, std::move(sub));
        }
        rhi::TextureUploadDescription desc;
        desc.setEntries(entries.cbegin(), entries.cend());
        up->uploadTexture(v.pageTable.get(), desc);
    }
};

StreamingVolumeRenderer::StreamingVolumeRenderer(std::shared_ptr<IBrickedVolumeProvider> provider,
                                                 std::shared_ptr<StreamingControl> control)
    : d(std::make_unique<Impl>())
{
    d->provider = std::move(provider);
    d->control = control ? std::move(control) : std::make_shared<StreamingControl>();
}
StreamingVolumeRenderer::~StreamingVolumeRenderer() = default;

std::shared_ptr<StreamingControl> StreamingVolumeRenderer::control() const { return d->control; }
std::size_t StreamingVolumeRenderer::residentVolumes() const noexcept { return d->volumes.size(); }
StreamingStats StreamingVolumeRenderer::stats(BrickedVolumeHandle handle) const
{
    const auto it = d->volumes.find(handle);
    return it == d->volumes.end() ? StreamingStats{} : it->second.stats;
}

void StreamingVolumeRenderer::initialize(GraphicsContext& gfx)
{
    registerVolumeShaders();
    auto vs = loadShader("streamed_volume.vert");
    auto fs = loadShader("streamed_volume.frag");
    auto fsOit = loadShader("streamed_volume_oit.frag");
    auto fsABuffer = loadShader("streamed_volume_abuffer.frag");
    if (!vs || !fs || !fsOit || !fsABuffer) {
        gfx.log().error("StreamingVolumeRenderer: built-in shaders are missing from the build");
        return;
    }
    d->vs = vs.value();
    d->fs = fs.value();
    d->fsOit = fsOit.value();
    d->fsABuffer = fsABuffer.value();
    rhi::Device* rhi = gfx.rhi();
    const int align = rhi->ubufAlignment();
    d->stride = static_cast<std::uint32_t>((sizeof(StreamUbo) + align - 1) / align * align);
    d->linear = adopt(rhi->newSampler(rhi::Sampler::Linear, rhi::Sampler::Linear, rhi::Sampler::None,
                                      rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
    d->nearest = adopt(rhi->newSampler(rhi::Sampler::Nearest, rhi::Sampler::Nearest, rhi::Sampler::None,
                                       rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
    d->depthSampler = adopt(rhi->newSampler(rhi::Sampler::Nearest, rhi::Sampler::Nearest, rhi::Sampler::None,
                                            rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
    if (!d->linear->create() || !d->nearest->create() || !d->depthSampler->create() || !d->flags.create(rhi))
        return;
    d->ready = d->growUbo(rhi, 4);
}

void StreamingVolumeRenderer::releaseResources(GraphicsContext& gfx)
{
    d->picker.release();
    for (auto& [h, v] : d->volumes)
        d->destroy(gfx, v);
    d->volumes.clear();
    d->pipelines.clear();
    d->drawSlots.clear();
    d->draws.clear();
    d->linear.reset();
    d->nearest.reset();
    d->depthSampler.reset();
    d->flags.reset();
    d->ubo.reset();
    d->ready = false;
}

void StreamingVolumeRenderer::prepare(const RenderScene& scene, FramePrepareContext& ctx)
{
    d->draws.clear();
    if (!d->ready || !d->provider)
        return;
    GraphicsContext& gfx = ctx.graphics();
    const RenderView& view = ctx.view();
    const std::uint64_t frame = ctx.frameIndex();

    // drop caches of volumes that have not been drawn for a long time (removed or hidden)
    for (auto it = d->volumes.begin(); it != d->volumes.end();) {
        if (frame > it->second.lastUsed + 600) {
            d->destroy(gfx, it->second);
            it = d->volumes.erase(it);
        } else {
            ++it;
        }
    }

    std::vector<const StreamedVolumeItem*> eligible;
    for (const StreamedVolumeItem& item : scene.items<StreamedVolumeItem>())
        if ((item.layerMask & view.layerMask) != 0)
            eligible.push_back(&item);
    if (eligible.empty())
        return;
    if (eligible.size() > d->capacity &&
        !d->growUbo(gfx.rhi(), static_cast<std::uint32_t>(std::max<std::size_t>(eligible.size(), d->capacity * 2)))) {
        gfx.log().error("StreamingVolumeRenderer: cannot grow the uniform buffer");
        return;
    }

    const StreamingSettings settings = d->control->settings();
    rhi::ResourceUpdateBatch* up = ctx.updates();
    d->flags.update(up);
    TranslucentRange baseRange;
    baseRange.opaqueDepth = ctx.opaqueDepthTexture();
    baseRange.aBuffer = ctx.aBuffer();
    for (const StreamedVolumeItem* item : eligible) {
        const auto source = d->provider->source(item->volume);
        if (!source)
            continue;
        const std::uint64_t revision = d->provider->revision(item->volume);
        GpuStreamed* gv = nullptr;
        if (auto it = d->volumes.find(item->volume); it != d->volumes.end() && it->second.revision == revision &&
                                                    it->second.cacheBytesAsked == settings.cacheBytes &&
                                                    it->second.loaderThreadsAsked == settings.loaderThreads) {
            gv = &it->second;
            gv->lastUsed = frame;
        } else {
            gv = d->createVolume(gfx, item->volume, source, revision, settings, frame);
        }
        if (!gv)
            continue;

        const BrickedVolumeInfo& info = gv->streamer->info();
        const VolumeGeometry& g = info.geometry;
        const auto texToPatient = inverse(g.patientToTextureMatrix());
        if (!texToPatient)
            continue;
        const Mat4 texToWorld = item->world * *texToPatient;
        const auto worldToTex = inverse(texToWorld);
        if (!worldToTex)
            continue; // degenerate entity transform

        // ---- the streaming view: what to load for this camera and look
        const auto enc = ImageVolume::textureEncodingFor(info.type);
        const double A = enc.scale * info.rescaleSlope;
        const double B = enc.offset * info.rescaleSlope + info.rescaleIntercept;
        const double low = item->window.low();
        const double width = std::max(item->window.high() - low, 1e-3);

        StreamView sv;
        sv.texToWorld = texToWorld;
        sv.cameraWorld = view.cameraPosition;
        sv.viewProjection = view.viewProjection;
        sv.perspective = view.projection.at(3, 2) != 0.0;
        sv.pixelScale = 2.0 / std::max(view.projection.at(1, 1) * std::max(view.height, 1), 1e-9);
        sv.lodBias = settings.lodBias;

        const Vec3 n = normalized(item->slice.normal);
        const Vec3 c0{texToPatient->at(0, 3), texToPatient->at(1, 3), texToPatient->at(2, 3)};
        Vec3 nTex;
        nTex.x = texToPatient->at(0, 0) * n.x + texToPatient->at(1, 0) * n.y + texToPatient->at(2, 0) * n.z;
        nTex.y = texToPatient->at(0, 1) * n.x + texToPatient->at(1, 1) * n.y + texToPatient->at(2, 1) * n.z;
        nTex.z = texToPatient->at(0, 2) * n.x + texToPatient->at(1, 2) * n.y + texToPatient->at(2, 2) * n.z;
        const double planeW = dot(n, item->slice.point - c0);

        const bool sliceMode = item->mode == VolumeRenderMode::Slice;
        std::uint64_t visibility = mix(static_cast<std::uint64_t>(item->mode) + 1, std::bit_cast<std::uint64_t>(low));
        if (sliceMode) {
            sv.slicePlaneTex = std::array<double, 4>{nTex.x, nTex.y, nTex.z, planeW};
        } else {
            // A brick is invisible when every transfer function entry its value range maps to is transparent.
            auto prefix = std::make_shared<std::array<int, TransferFunction::kLutSize + 1>>();
            (*prefix)[0] = 0;
            for (int i = 0; i < TransferFunction::kLutSize; ++i)
                (*prefix)[static_cast<std::size_t>(i) + 1] = (*prefix)[static_cast<std::size_t>(i)] + (item->lut[static_cast<std::size_t>(i)][3] > 0 ? 1 : 0);
            const double slope = info.rescaleSlope, intercept = info.rescaleIntercept;
            sv.mayContribute = [prefix, slope, intercept, low, width](const StoredRange& r) {
                const auto toIndex = [&](double stored) {
                    const double w = std::clamp((stored * slope + intercept - low) / width, 0.0, 1.0);
                    return w * (TransferFunction::kLutSize - 1);
                };
                double a = toIndex(r.lo), b = toIndex(r.hi);
                if (a > b)
                    std::swap(a, b);
                const int i0 = std::max(static_cast<int>(std::floor(a)), 0);
                const int i1 = std::min(static_cast<int>(std::ceil(b)), TransferFunction::kLutSize - 1);
                return (*prefix)[static_cast<std::size_t>(i1) + 1] - (*prefix)[static_cast<std::size_t>(i0)] > 0;
            };
            visibility = mix(visibility, std::bit_cast<std::uint64_t>(width));
            visibility = mix(visibility, std::hash<std::string_view>{}(std::string_view(
                                                  reinterpret_cast<const char*>(item->lut.data()), sizeof(item->lut))));
        }
        sv.visibilityRevision = visibility;

        // ---- stream: collect finished bricks, upload them, refresh the page table
        const std::vector<BrickUpload> bricks = gv->streamer->update(sv);
        Impl::uploadBricks(*gv, bricks, up);
        Impl::uploadPageTable(*gv, up);
        if (!gv->streamer->settled())
            ctx.requestRedraw();

        gv->stats.active = true;
        gv->stats.dims = g.dims;
        gv->stats.brickSize = info.brickSize;
        gv->stats.levels = gv->streamer->layout().levelCount();
        gv->stats.fullBytes = info.fullBytes();
        gv->stats.cacheBytes = gv->bytes;
        gv->stats.streamer = gv->streamer->stats();
        d->control->publish(gv->stats);

        // ---- draw
        const std::size_t drawIndex = d->draws.size();
        DrawSlot& slot = d->slotFor(gfx, drawIndex, *gv);

        const auto* lutBytes = reinterpret_cast<const char*>(item->lut.data());
        const std::size_t lutSize = sizeof(item->lut);
        const std::size_t hash = std::hash<std::string_view>{}(std::string_view(lutBytes, lutSize));
        if (hash != slot.lutHash) {
            rhi::TextureSubresourceUploadDescription sub(lutBytes, static_cast<std::uint32_t>(lutSize));
            up->uploadTexture(slot.lut.get(), rhi::TextureUploadDescription{rhi::TextureUploadEntry(0, 0, sub)});
            slot.lutHash = hash;
        }

        const Vec3 eyeTex = transformPoint(*worldToTex, view.cameraPosition);

        const Vec3 ext = g.extentMm();
        const double minSpacing = std::min({g.spacing.x, g.spacing.y, g.spacing.z});
        double step = item->sampleDistanceMm > 0 ? item->sampleDistanceMm : 0.5 * minSpacing;
        step = std::max(step, length(ext) / 3500.0); // bounded ray length in the shader loop

        const auto cells = gv->streamer->pageTableDims();
        const BrickLayout& layout = gv->streamer->layout();
        const int slotDim = layout.slotDim();

        StreamUbo u{};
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
        u.plane[0] = static_cast<float>(nTex.x);
        u.plane[1] = static_cast<float>(nTex.y);
        u.plane[2] = static_cast<float>(nTex.z);
        u.plane[3] = static_cast<float>(planeW);
        for (int a = 0; a < 3; ++a) {
            u.dims0[a] = static_cast<float>(g.dims[static_cast<std::size_t>(a)]);
            u.cellSize[a] = static_cast<float>(static_cast<double>(layout.brickSize()) / g.dims[static_cast<std::size_t>(a)]);
            u.atlasInfo[a] = static_cast<float>(gv->slotGrid[static_cast<std::size_t>(a)] * slotDim);
            u.pageInfo[a] = static_cast<float>(cells[static_cast<std::size_t>(a)]);
        }
        u.dims0[3] = static_cast<float>(layout.brickSize());
        u.cellSize[3] = static_cast<float>(BrickLayout::kBorder);
        u.atlasInfo[3] = static_cast<float>(slotDim);

        const std::uint32_t offset = static_cast<std::uint32_t>(drawIndex) * d->stride;
        up->updateDynamicBuffer(d->ubo.get(), offset, sizeof(StreamUbo), &u);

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

void StreamingVolumeRenderer::render(RenderContext& ctx, const RenderQueue& queue)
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

std::uint64_t StreamingVolumeRenderer::pickMemoryBytes() const { return d->picker.bytes(); }

bool StreamingVolumeRenderer::pickHits(const RendererPickRequest& req, RendererPickHitsCallback done)
{
    if (!d->ready || !d->provider)
        return false;
    std::vector<VolumePickItem> items;
    for (const StreamedVolumeItem& v : req.snapshot.items<StreamedVolumeItem>()) {
        if ((v.layerMask & req.view.layerMask) == 0)
            continue;
        // Picking sees what is on screen: the bricks resident now. Nothing is loaded for a pick.
        const auto it = d->volumes.find(v.volume);
        if (it == d->volumes.end() || it->second.revision != d->provider->revision(v.volume))
            continue;
        const GpuStreamed& gv = it->second;
        const BrickedVolumeInfo& info = gv.streamer->info();
        const BrickLayout& layout = gv.streamer->layout();
        const auto cells = gv.streamer->pageTableDims();
        VolumePickItem item;
        item.entity = v.entity;
        item.world = v.world;
        item.mode = v.mode;
        item.window = v.window;
        item.lut = v.lut;
        item.opacityScale = v.opacityScale;
        item.sampleDistanceMm = v.sampleDistanceMm;
        item.slice = v.slice;
        item.geometry = info.geometry;
        item.type = info.type;
        item.rescaleSlope = info.rescaleSlope;
        item.rescaleIntercept = info.rescaleIntercept;
        item.texture = gv.atlas.get();
        item.pageTable = gv.pageTable.get();
        item.brickSize = static_cast<float>(layout.brickSize());
        item.slotDim = static_cast<float>(layout.slotDim());
        item.border = static_cast<float>(BrickLayout::kBorder);
        for (std::size_t a = 0; a < 3; ++a) {
            item.cellSize[a] = static_cast<float>(static_cast<double>(layout.brickSize()) / info.geometry.dims[a]);
            item.atlasSize[a] = static_cast<float>(gv.slotGrid[a] * layout.slotDim());
            item.pageCells[a] = static_cast<float>(cells[a]);
        }
        item.bricked = v.volume;
        items.push_back(std::move(item));
    }
    return d->picker.record(req, items, true, std::move(done));
}

} // namespace mvx
