// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/segmentation/SegmentationRenderer.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <unordered_map>
#include <unordered_set>

#include <mvx/detail/shaders_segmentation.hpp>
#include <mvx/detail/shaders_segmentation_abuffer.hpp>
#include <mvx/detail/shaders_segmentation_oit.hpp>
#include <mvx/detail/shaders_segmentation_pick_vert.hpp>
#include <mvx/detail/shaders_segmentation_vert.hpp>
#include <mvx/graphics/ShaderLoader.hpp>
#include <mvx/rendering/PickSupport.hpp>
#include <mvx/rendering/SlabBindings.hpp>
#include <mvx/volume/VolumeItem.hpp>

#include "../volume/SlabSupport.hpp"
#include "SegmentationTextureCache.hpp"

namespace mvx {

namespace {

constexpr std::uint32_t kMaxPickedItems = 256;

/// std140 layout of SegmentationData in segmentation_common.glsl.
struct Ubo {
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
    std::int32_t dims[4];
    std::uint32_t control[4];
    std::uint32_t pickInfo[4];
    float boundary[4];
    float pickNdc[4];
    float clip[RenderView::kMaxClipPlanes][4];
};

struct PaletteHeader {
    std::uint32_t count = 0, pad[3]{};
};
struct PaletteEntry {
    std::uint32_t id, flags;
    float opacity;
    std::uint32_t pad;
    float color[4];
};

void copy(float* dst, const Mat4& m)
{
    for (std::size_t i = 0; i < 16; ++i)
        dst[i] = static_cast<float>(m.m[i]);
}

/// A^T n: the direction `n` of a plane in the space that `a` maps *to*, expressed in the space it maps *from*.
Vec3 transposed(const Mat4& a, const Vec3& n)
{
    return {a.at(0, 0) * n.x + a.at(1, 0) * n.y + a.at(2, 0) * n.z,
            a.at(0, 1) * n.x + a.at(1, 1) * n.y + a.at(2, 1) * n.z,
            a.at(0, 2) * n.x + a.at(1, 2) * n.y + a.at(2, 2) * n.z};
}

/// One segmentation of a snapshot, resolved against the libraries.
struct Source {
    const SegmentationItem* item = nullptr;
    LabelSnapshot data;
    VolumeGeometry geometry;                   ///< of the label map, in the source image's patient frame
    std::shared_ptr<const ImageVolume> image;  ///< may be null
    Mat4 imageWorldToPatient;                  ///< world -> patient space of `image`
    std::uint64_t sortKey = 0;                 ///< draw order: the larger is on top
};

/// The drawn copy of the image `item` segments, whose transform registers the two: the one on the same entity, else
/// one with the same transform, else the only placement there is (among those in this view, or anywhere when none is
/// in this view). nullptr when the image is drawn in several other places: it is then taken to be registered with the
/// label map, rather than guessing one of them.
const VolumeItem* shownSource(const SceneRenderData& snapshot, const RenderView& view, const SegmentationItem& item)
{
    const VolumeItem* sameWorld = nullptr;
    const VolumeItem* only[2]{};  // [visible here], [anywhere]
    bool several[2]{};
    for (const VolumeItem& v : snapshot.items<VolumeItem>()) {
        if (!(v.volume == item.sourceVolume))
            continue;
        if (v.entity == item.entity)
            return &v;
        const bool here = (v.layerMask & view.layerMask) != 0;
        if (v.world.m == item.world.m && (!sameWorld || here))
            sameWorld = &v;
        for (const int set : {here ? 0 : 1, 1}) {
            if (only[set] && !(only[set]->world.m == v.world.m))
                several[set] = true;
            only[set] = &v;
        }
    }
    if (sameWorld)
        return sameWorld;
    const int set = only[0] ? 0 : 1;
    return several[set] ? nullptr : only[set];
}

/// The visible segmentations of `snapshot` in `view`, bottom to top.
std::vector<Source> gather(const SceneRenderData& snapshot, const RenderView& view, const ILabelVolumeProvider& labels,
                           const IVolumeProvider* images)
{
    std::vector<Source> out;
    for (const SegmentationItem& item : snapshot.items<SegmentationItem>()) {
        if ((item.layerMask & view.layerMask) == 0 || !(item.opacity > 0.0f))
            continue;
        Source s;
        s.item = &item;
        s.data = labels.snapshot(item.labels);
        if (!s.data)
            continue;
        s.geometry = s.data.volume->geometry();
        Mat4 imageWorld = item.world;
        const VolumeItem* shown = nullptr; // the source image as it is drawn: its transform and its depth
        if (images && item.sourceVolume.isValid()) {
            s.image = images->volume(item.sourceVolume);
            if (s.image)
                s.geometry = s.geometry.convertedTo(s.image->geometry().frame);
        }
        if (item.sourceVolume.isValid()) {
            shown = shownSource(snapshot, view, item);
            if (shown)
                imageWorld = shown->world;
        }
        const auto toPatient = inverse(imageWorld);
        if (!toPatient)
            continue;
        s.imageWorldToPatient = *toPatient;

        // Sorted like the source image, a hair nearer, so that the overlay is drawn right after it.
        const std::uint32_t layer = static_cast<std::uint32_t>(std::countr_zero(item.layerMask));
        double depth = view.normalizedDepth(transformPoint(item.world, s.geometry.centerPatient()));
        if (shown && s.image)
            depth = view.normalizedDepth(transformPoint(shown->world, s.image->geometry().centerPatient())) - 2.0 / 65535.0;
        s.sortKey = sortkey::transparent(layer, item.priority, depth);
        out.push_back(std::move(s));
    }
    std::sort(out.begin(), out.end(), [](const Source& a, const Source& b) {
        return a.sortKey != b.sortKey ? a.sortKey < b.sortKey : a.item->entity.id < b.item->entity.id;
    });
    return out;
}

/// The part of the uniform block that drawing and picking share. False for a degenerate camera or transform.
bool fillUbo(Ubo& u, const RenderView& view, const Source& s, Mat4& texToPatient, Mat4& texToWorld)
{
    const SegmentationItem& item = *s.item;
    const VolumeGeometry& g = s.geometry;
    const auto toPatient = inverse(g.patientToTextureMatrix());
    if (!toPatient)
        return false;
    texToPatient = *toPatient;
    texToWorld = item.world * texToPatient;
    const auto worldToTex = inverse(texToWorld);
    if (!worldToTex)
        return false;
    std::memcpy(u.viewProj, view.viewProjection.m.data(), sizeof(u.viewProj));
    copy(u.texToWorld, texToWorld);
    Mat4 grad; // inverse transpose of the linear part of texToWorld
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            grad.at(r, c) = worldToTex->at(c, r);
    copy(u.gradToWorld, grad);
    if (!ndcToTexMatrix(view, *worldToTex, u.ndcToTex))
        return false;
    const Vec3 eyeTex = transformPoint(*worldToTex, view.cameraPosition);
    u.eyeTex[0] = static_cast<float>(eyeTex.x);
    u.eyeTex[1] = static_cast<float>(eyeTex.y);
    u.eyeTex[2] = static_cast<float>(eyeTex.z);
    u.lightDir[0] = view.lighting.directionToLight.x;
    u.lightDir[1] = view.lighting.directionToLight.y;
    u.lightDir[2] = view.lighting.directionToLight.z;
    u.viewport[0] = static_cast<float>(view.width);
    u.viewport[1] = static_cast<float>(view.height);
    u.params[2] = item.opacity;
    u.params[3] = item.mode == SegmentationViewMode::Slice ? 2.0f : 0.0f;
    const Vec3 ext = g.extentMm();
    u.extentMm[0] = static_cast<float>(ext.x);
    u.extentMm[1] = static_cast<float>(ext.y);
    u.extentMm[2] = static_cast<float>(ext.z);
    u.invDims[3] = item.shaded ? 1.0f : 0.0f;
    for (std::size_t a = 0; a < 3; ++a) {
        u.dims[a] = g.dims[a];
        u.invDims[a] = 1.0f / static_cast<float>(g.dims[a]);
    }
    // slice plane in texture space: n_tex = A^T n, dot(n_tex, tex) = dot(n, point - c)
    const Vec3 n = normalized(item.slice.normal);
    const Vec3 c0{texToPatient.at(0, 3), texToPatient.at(1, 3), texToPatient.at(2, 3)};
    const Vec3 nTex = transposed(texToPatient, n);
    u.plane[0] = static_cast<float>(nTex.x);
    u.plane[1] = static_cast<float>(nTex.y);
    u.plane[2] = static_cast<float>(nTex.z);
    u.plane[3] = static_cast<float>(dot(n, item.slice.point - c0));
    u.control[0] = static_cast<std::uint32_t>(item.style);
    u.control[1] = item.highlightedLabel;
    u.boundary[0] = std::max(item.boundaryWidthPixels, 0.5f);
    u.dims[3] = view.clipPlaneCount;
    for (int i = 0; i < view.clipPlaneCount; ++i) {
        const ClipPlane& plane = view.clipPlanes[i];
        const Vec3 world{plane.normal.x, plane.normal.y, plane.normal.z};
        const Vec3 t = transposed(texToWorld, world);
        u.clip[i][0] = static_cast<float>(t.x);
        u.clip[i][1] = static_cast<float>(t.y);
        u.clip[i][2] = static_cast<float>(t.z);
        u.clip[i][3] = static_cast<float>(
            dot(world, {texToWorld.at(0, 3), texToWorld.at(1, 3), texToWorld.at(2, 3)}) + plane.offset);
    }
    return true;
}

/// What a view keeps on the GPU for one label map.
struct Resident {
    std::shared_ptr<SharedGpuLabels> labels;
    std::shared_ptr<const LabelTable> table; ///< the one in `palette`
    RhiPtr<rhi::Buffer> palette;
    std::uint64_t lastUsed = 0;
};

RhiPtr<rhi::Buffer> makePalette(rhi::Device* rhi, const LabelTable& table, rhi::ResourceUpdateBatch* up)
{
    const PaletteHeader header{static_cast<std::uint32_t>(table.size()), {}};
    std::vector<PaletteEntry> entries;
    entries.reserve(std::max<std::size_t>(table.size(), 1));
    for (const SegmentationLabel& l : table.labels())
        entries.push_back({l.id, (l.visible ? 1u : 0u) | (l.pickable ? 2u : 0u), l.opacity, 0,
                           {l.color.x, l.color.y, l.color.z, 1.0f}});
    if (entries.empty())
        entries.push_back({}); // a binding may not be empty
    std::vector<std::byte> bytes(sizeof(header) + entries.size() * sizeof(PaletteEntry));
    std::memcpy(bytes.data(), &header, sizeof(header));
    std::memcpy(bytes.data() + sizeof(header), entries.data(), entries.size() * sizeof(PaletteEntry));
    auto buffer = adopt(rhi->newBuffer(rhi::Buffer::Static, rhi::Buffer::StorageBuffer,
                                       static_cast<std::uint32_t>(bytes.size())));
    if (!buffer->create())
        return {};
    up->uploadStaticBuffer(buffer.get(), bytes.data());
    return buffer;
}

struct DrawSlot {
    std::map<SlabBindingKey, RhiPtr<rhi::ShaderResourceBindings>> srbs;
    const rhi::Texture* boundLabels = nullptr;
    std::uint64_t boundSerial = 0;
    const rhi::Buffer* boundPalette = nullptr;
    const rhi::Buffer* boundUbo = nullptr;
    rhi::Texture* labels = nullptr;
    rhi::Texture* blocks = nullptr;
    rhi::Buffer* palette = nullptr;
};

struct PipelineKey {
    TransparencyMode mode;
    int samples;
    rhi::RenderPassDescriptor* rp;
    friend bool operator<(const PipelineKey& a, const PipelineKey& b)
    {
        return std::tie(a.mode, a.samples, a.rp) < std::tie(b.mode, b.samples, b.rp);
    }
};

struct Draw {
    rhi::GraphicsPipeline* pipeline = nullptr;
    std::size_t slot = 0;
    std::uint32_t dynamicOffset = 0;
};

/// What turns a picked voxel into a hit (outlives the snapshot).
struct Resolve {
    Entity entity;
    int priority = 0;
    Mat4 world, worldInverse, texToPatient, imageWorldToPatient;
    VolumeGeometry geometry;
    LabelSnapshot data;
    LabelVolumeHandle handle;
    VolumeHandle sourceVolume;
    std::shared_ptr<const ImageVolume> image;
    bool slice = false;
    Vec3 planeNormal;
    SegmentationPickPolicy policy = SegmentationPickPolicy::FirstVisible;
    std::uint32_t firstColumn = 0, columns = 1;
};

PickHit resolveHit(const Resolve& r, const Vec3& tex, const std::uint32_t* label, const std::uint32_t* extra,
                   const Vec3& eye, const Vec3& forward, bool orthographic)
{
    PickHit hit;
    SegmentationPickDetail d;
    d.patientPosition = transformPoint(r.texToPatient, tex);
    hit.entity = r.entity;
    hit.position = transformPoint(r.world, d.patientPosition);
    hit.priority = r.priority;
    hit.surface = r.slice ? PickSurface::SegmentationSlice : PickSurface::Segmentation;

    d.labelVolume = r.handle;
    d.labelId = label[0];
    d.voxelIndex = {static_cast<int>(label[1]), static_cast<int>(label[2]), static_cast<int>(label[3])};
    d.previousLabelId = extra[0];
    d.voxel = r.geometry.patientToVoxel(d.patientPosition);
    d.revision = r.data.revision;
    d.tableRevision = r.data.tableRevision;
    d.policy = r.policy;
    if (d.labelId != 0) {
        const SegmentationLabel* listed = r.data.table->find(d.labelId);
        d.color = listed ? listed->color : defaultLabelColor(d.labelId);
        d.opacity = listed ? listed->opacity : 1.0f;
        if (listed) {
            d.name = listed->name;
            if (!listed->metadata.empty())
                d.metadata = std::shared_ptr<const std::map<std::string, std::string>>(r.data.table, &listed->metadata);
        }
    }
    if (r.sourceVolume.isValid())
        d.sourceVolume = r.sourceVolume;
    if (r.image) {
        const VolumeGeometry& g = r.image->geometry();
        const Vec3 voxel = g.patientToVoxel(transformPoint(r.imageWorldToPatient, hit.position));
        d.sourceVoxel = voxel;
        if (g.containsIndex(voxel)) {
            const double v[3]{voxel.x, voxel.y, voxel.z};
            std::array<int, 3> index{};
            for (std::size_t a = 0; a < 3; ++a)
                index[a] = std::clamp(static_cast<int>(std::floor(v[a] + 0.5)), 0, g.dims[a] - 1);
            d.sourceVoxelIndex = index;
            d.sourceImageValue = r.image->value(index[0], index[1], index[2]);
        }
    }

    // the normal of the voxel face the ray entered through, or of the slice plane
    Vec3 normal{};
    if (r.slice)
        normal = transposed(r.worldInverse, r.planeNormal);
    else if (extra[1] < 3)
        normal = transposed(r.worldInverse, r.geometry.direction[extra[1]]);
    if (dot(normal, normal) > 0.0) {
        normal = normalized(normal);
        const Vec3 toEye = orthographic ? forward * -1.0 : normalized(eye - hit.position);
        hit.normal = dot(normal, toEye) < 0.0 ? normal * -1.0 : normal;
        hit.hasNormal = true;
    }
    hit.detail = std::move(d);
    return hit;
}

} // namespace

struct SegmentationRenderer::Impl {
    std::shared_ptr<ILabelVolumeProvider> labels;
    std::shared_ptr<IVolumeProvider> images;
    std::shared_ptr<SegmentationTextureCache> cache;
    std::unordered_map<LabelVolumeHandle, Resident> residents;
    std::unordered_set<LabelVolumeHandle> unsupportedLogged;
    std::uint64_t uploads = 0;
    std::uint64_t frame = 0;
    bool ready = false;

    // drawing
    rhi::Shader vs, fs, fsOit, fsABuffer;
    RhiPtr<rhi::Buffer> ubo;
    std::uint32_t stride = 0, capacity = 0;
    SlabFlags flags;
    RhiPtr<rhi::Sampler> nearest;
    std::vector<DrawSlot> slots;
    std::vector<Draw> draws;
    std::map<PipelineKey, RhiPtr<rhi::GraphicsPipeline>> pipelines;

    // picking
    rhi::Shader pickVs, pickFs;
    PickTarget target;
    PickBufferPool ubos;
    RhiPtr<rhi::GraphicsPipeline> pickPipeline;

    /// The textures and palette of `handle` as of `data`, uploading through `up` what is missing. nullptr when the
    /// map is unsupported (`why` says so) or cannot be used in this frame yet (`why` stays empty).
    Resident* resident(GraphicsContext& gfx, LabelVolumeHandle handle, const LabelSnapshot& data,
                       rhi::ResourceUpdateBatch* up, std::string* why)
    {
        if (auto ok = SegmentationRenderer::supports(gfx, *data.volume); !ok) {
            if (unsupportedLogged.insert(handle).second)
                gfx.log().error("SegmentationRenderer: " + ok.error().message);
            if (why)
                *why = ok.error().message;
            residents.erase(handle);
            return nullptr;
        }
        Resident& r = residents[handle];
        r.lastUsed = frame;
        if (!r.labels || r.labels->revision != data.revision) {
            auto got = cache->acquire(gfx, labels, handle, data, up);
            if (!got.labels) {
                residents.erase(handle);
                if (why)
                    *why = "segmentation: the label textures could not be created";
                return nullptr;
            }
            if (got.uploaded)
                ++uploads;
            r.labels = std::move(got.labels);
        }
        if (!r.palette || r.table != data.table) {
            r.palette = makePalette(gfx.rhi(), *data.table, up);
            if (!r.palette) {
                residents.erase(handle);
                return nullptr;
            }
            r.table = data.table;
        }
        return &r;
    }

    rhi::ShaderResourceBindings* srbFor(rhi::Device* rhi, DrawSlot& s, const TranslucentRange& range)
    {
        const SlabBindingKey key = slabKey(range, flags);
        if (auto it = s.srbs.find(key); it != s.srbs.end())
            return it->second.get();
        const auto vert = rhi::ShaderResourceBinding::VertexStage;
        const auto frag = rhi::ShaderResourceBinding::FragmentStage;
        auto srb = adopt(rhi->newShaderResourceBindings());
        std::vector<rhi::ShaderResourceBinding> bindings{
            rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(0, vert | frag, ubo.get(), sizeof(Ubo)),
            rhi::ShaderResourceBinding::sampledTexture(1, frag, s.labels, nearest.get()),
            rhi::ShaderResourceBinding::sampledTexture(2, frag, s.blocks, nearest.get()),
            rhi::ShaderResourceBinding::bufferLoad(3, frag, s.palette),
            rhi::ShaderResourceBinding::sampledTexture(8, frag, const_cast<rhi::Texture*>(key.opaque), nearest.get()),
            rhi::ShaderResourceBinding::sampledTexture(9, frag, const_cast<rhi::Texture*>(key.nearDepth), nearest.get()),
            rhi::ShaderResourceBinding::sampledTexture(10, frag, const_cast<rhi::Texture*>(key.farDepth), nearest.get()),
            rhi::ShaderResourceBinding::uniformBuffer(11, frag, const_cast<rhi::Buffer*>(key.flags))};
        appendABufferBindings(bindings, key);
        srb->setBindings(std::move(bindings));
        if (!srb->create())
            return nullptr;
        if (s.srbs.size() > 64)
            s.srbs.clear();
        return s.srbs.emplace(key, std::move(srb)).first->second.get();
    }

    rhi::GraphicsPipeline* pipelineFor(GraphicsContext& gfx, const PipelineKey& key, rhi::ShaderResourceBindings* srb)
    {
        if (auto it = pipelines.find(key); it != pipelines.end())
            return it->second.get();
        const bool oit = key.mode == TransparencyMode::WeightedBlended;
        const bool abuffer = key.mode == TransparencyMode::ABuffer;
        auto p = adopt(gfx.rhi()->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, vs}, {rhi::ShaderStage::Fragment, abuffer ? fsABuffer : oit ? fsOit : fs}});
        p->setVertexInputLayout({});
        p->setSampleCount(key.samples);
        p->setTopology(rhi::GraphicsPipeline::Triangles);
        p->setCullMode(rhi::GraphicsPipeline::None);
        p->setDepthTest(false);
        p->setDepthWrite(false);
        if (abuffer) {
            rhi::GraphicsPipeline::TargetBlend noColor;
            noColor.colorWrite = rhi::GraphicsPipeline::ColorMask(0);
            p->setTargetBlends({noColor});
        } else if (oit) {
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
            gfx.log().error("SegmentationRenderer: graphics pipeline creation failed");
            return nullptr;
        }
        rhi::GraphicsPipeline* raw = p.get();
        pipelines.emplace(key, std::move(p));
        return raw;
    }
};

SegmentationRenderer::SegmentationRenderer(std::shared_ptr<ILabelVolumeProvider> labels,
                                           std::shared_ptr<IVolumeProvider> images)
    : d(std::make_unique<Impl>())
{
    d->labels = std::move(labels);
    d->images = std::move(images);
}
SegmentationRenderer::~SegmentationRenderer() = default;

std::uint64_t SegmentationRenderer::textureUploads() const noexcept { return d->uploads; }
std::size_t SegmentationRenderer::residentLabelVolumes() const noexcept { return d->residents.size(); }

Result<void> SegmentationRenderer::supports(const GraphicsContext& gfx, const LabelVolume& volume)
{
    rhi::Device* rhi = gfx.rhi();
    const int limit = rhi->resourceLimit(rhi::ResourceLimit::Texture3DSizeMax);
    for (const int n : volume.geometry().dims)
        if (n > limit)
            return makeError(ErrorCode::Unsupported,
                             "segmentation: the label map exceeds the device's 3D texture limit of " +
                                 std::to_string(limit) + " voxels per axis");
    const rhi::Texture::Format format = volume.type() == LabelType::UInt8    ? rhi::Texture::R8UI
                                        : volume.type() == LabelType::UInt16 ? rhi::Texture::R16UI
                                                                             : rhi::Texture::R32UI;
    if (!rhi->isTextureFormatSupported(format))
        return makeError(ErrorCode::Unsupported, "segmentation: the device cannot sample this label format");
    return {};
}

void SegmentationRenderer::initialize(GraphicsContext& gfx)
{
    detail::registerShaders_segmentation();
    detail::registerShaders_segmentation_vert();
    detail::registerShaders_segmentation_pick_vert();
    detail::registerShaders_segmentation_oit();
    detail::registerShaders_segmentation_abuffer();
    const auto load = [&](const char* name, rhi::Shader& out) {
        auto s = loadShader(name);
        if (s)
            out = s.value();
        return static_cast<bool>(s);
    };
    if (!load("segmentation.vert", d->vs) || !load("segmentation.frag", d->fs) || !load("segmentation_oit.frag", d->fsOit) ||
        !load("segmentation_abuffer.frag", d->fsABuffer) || !load("segmentation_pick.vert", d->pickVs) ||
        !load("segmentation_pick.frag", d->pickFs)) {
        gfx.log().error("SegmentationRenderer: built-in shaders are missing from the build");
        return;
    }
    rhi::Device* rhi = gfx.rhi();
    const int align = rhi->ubufAlignment();
    d->stride = static_cast<std::uint32_t>((sizeof(Ubo) + align - 1) / align * align);
    d->nearest = adopt(rhi->newSampler(rhi::Sampler::Nearest, rhi::Sampler::Nearest, rhi::Sampler::None,
                                       rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge));
    if (!d->nearest->create() || !d->flags.create(rhi))
        return;
    d->cache = gfx.sharedResources()->acquire<SegmentationTextureCache>(
        nullptr, [] { return std::make_shared<SegmentationTextureCache>(); });
    d->ready = true;
}

void SegmentationRenderer::releaseResources(GraphicsContext&)
{
    d->pickPipeline.reset();
    d->target.release();
    d->ubos.release();
    d->draws.clear();
    d->slots.clear();
    d->pipelines.clear();
    d->residents.clear();
    d->cache.reset();
    d->nearest.reset();
    d->flags.reset();
    d->ubo.reset();
    d->capacity = 0;
    d->ready = false;
}

void SegmentationRenderer::prepare(const RenderScene& scene, FramePrepareContext& ctx)
{
    d->draws.clear();
    if (!d->ready || !d->labels || !scene.hasSnapshot())
        return;
    d->frame = ctx.frameIndex();
    for (auto it = d->residents.begin(); it != d->residents.end();) // removed or hidden for long
        it = d->frame > it->second.lastUsed + 600 ? d->residents.erase(it) : std::next(it);

    GraphicsContext& gfx = ctx.graphics();
    const RenderView& view = ctx.view();
    const std::vector<Source> sources = gather(scene.snapshot(), view, *d->labels, d->images.get());
    if (sources.empty())
        return;
    if (sources.size() > d->capacity) {
        const auto capacity = static_cast<std::uint32_t>(std::max<std::size_t>({sources.size(), d->capacity * 2u, 4u}));
        d->ubo = adopt(gfx.rhi()->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, d->stride * capacity));
        if (!d->ubo->create()) {
            gfx.log().error("SegmentationRenderer: cannot create the uniform buffer");
            d->capacity = 0;
            return;
        }
        d->capacity = capacity;
    }

    rhi::ResourceUpdateBatch* up = ctx.updates();
    d->flags.update(up);
    TranslucentRange baseRange;
    baseRange.opaqueDepth = ctx.opaqueDepthTexture();
    baseRange.aBuffer = ctx.aBuffer();
    for (const Source& s : sources) {
        Resident* r = d->resident(gfx, s.item->labels, s.data, up, nullptr);
        if (!r)
            continue;
        if (!gfx.rhi()->isAvailable(r->labels->uploadStamp)) {
            ctx.requestRedraw(); // another view's upload is not ordered before this frame
            continue;
        }
        Ubo u{};
        Mat4 texToPatient, texToWorld;
        if (!fillUbo(u, view, s, texToPatient, texToWorld))
            continue;

        const std::size_t index = d->draws.size();
        if (index >= d->slots.size())
            d->slots.resize(index + 1);
        DrawSlot& slot = d->slots[index];
        slot.labels = r->labels->labels.get();
        slot.blocks = r->labels->blocks.get();
        slot.palette = r->palette.get();
        if (slot.boundSerial != slot.labels->serial() || slot.boundPalette != slot.palette || slot.boundUbo != d->ubo.get()) {
            slot.srbs.clear();
            slot.boundSerial = slot.labels->serial();
            slot.boundPalette = slot.palette;
            slot.boundUbo = d->ubo.get();
        }
        const auto offset = static_cast<std::uint32_t>(index) * d->stride;
        up->updateDynamicBuffer(d->ubo.get(), offset, sizeof(Ubo), &u);

        const TransparencyMode mode = ctx.transparencyMode();
        const PipelineKey key{mode, mode == TransparencyMode::WeightedBlended ? 1 : ctx.sampleCount(),
                              ctx.translucentRenderPassDescriptor()};
        rhi::ShaderResourceBindings* layout = d->srbFor(gfx.rhi(), slot, baseRange);
        rhi::GraphicsPipeline* pipeline = layout ? d->pipelineFor(gfx, key, layout) : nullptr;
        if (!pipeline)
            continue;
        d->draws.push_back({pipeline, index, offset});
        ctx.submitTranslucent(s.sortKey, static_cast<std::uint32_t>(index));
    }
}

void SegmentationRenderer::render(RenderContext& ctx, const RenderQueue& queue)
{
    rhi::CommandBuffer* cb = ctx.commandBuffer();
    rhi::GraphicsPipeline* bound = nullptr;
    const TranslucentRange& range = ctx.translucentRange();
    if (!range.opaqueDepth)
        return;
    for (const RenderQueueEntry& e : queue.entries()) {
        const Draw& draw = d->draws[e.payload];
        rhi::ShaderResourceBindings* srb = d->srbFor(ctx.graphics().rhi(), d->slots[draw.slot], range);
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

std::uint64_t SegmentationRenderer::pickMemoryBytes() const { return d->target.bytes() + d->ubos.bytes(); }

bool SegmentationRenderer::pickHits(const RendererPickRequest& req, RendererPickHitsCallback done)
{
    const RenderView& view = req.view;
    if (!d->ready || !d->labels || !req.commandBuffer || !done || !pickPixelInside(view, req.pixel))
        return false;
    GraphicsContext& gfx = req.graphics;
    rhi::Device* rhi = gfx.rhi();
    std::vector<Source> sources = gather(req.snapshot, view, *d->labels, d->images.get());
    if (sources.empty())
        return false;
    std::reverse(sources.begin(), sources.end()); // topmost first: ties between hits keep this order
    if (sources.size() > kMaxPickedItems)
        sources.resize(kMaxPickedItems);

    const SegmentationPickOptions& options = req.query.segmentation;
    const std::uint32_t wanted = std::clamp<std::uint32_t>(req.query.maxHits, 1u, kMaxPickHits);
    const std::uint32_t perItem = options.policy == SegmentationPickPolicy::AllRegions
                                      ? std::clamp<std::uint32_t>(options.maxRegions, 1u, wanted)
                                      : 1u;
    const std::uint32_t maxColumns = static_cast<std::uint32_t>(sources.size()) * perItem;
    if (!d->target.ensure(gfx, std::min(maxColumns, PickTarget::kMaxColumns),
                          {rhi::Texture::RGBA32F, rhi::Texture::RGBA32UI, rhi::Texture::RGBA32UI}))
        return false;
    rhi::Buffer* ubo = d->ubos.acquire(rhi, d->stride * static_cast<std::uint32_t>(sources.size()));
    if (!ubo)
        return false;

    rhi::ResourceUpdateBatch* up = rhi->nextResourceUpdateBatch();
    std::vector<Resolve> resolves;
    std::vector<RhiPtr<rhi::ShaderResourceBindings>> srbs;
    std::uint32_t column = 0;
    for (const Source& s : sources) {
        std::string why;
        Resident* r = d->resident(gfx, s.item->labels, s.data, up, &why);
        if (!r) {
            if (req.unsupported && !why.empty())
                *req.unsupported = why;
            continue;
        }
        if (!rhi->isAvailable(r->labels->uploadStamp) || column + perItem > d->target.columns())
            continue;
        const bool slice = s.item->mode == SegmentationViewMode::Slice;
        const std::uint32_t columns = slice ? 1u : perItem;
        Ubo u{};
        Resolve res;
        Mat4 texToWorld;
        if (!fillUbo(u, view, s, res.texToPatient, texToWorld))
            continue;
        const auto worldInverse = inverse(s.item->world);
        if (!worldInverse)
            continue;
        u.control[2] = static_cast<std::uint32_t>(options.policy);
        u.control[3] = options.labelId;
        u.pickInfo[0] = column;
        u.pickInfo[1] = options.includeTransparent ? 1u : 0u;
        u.pickInfo[2] = options.includeBackground ? 1u : 0u;
        u.pickNdc[0] = static_cast<float>(2.0 * (req.pixel.x() + 0.5) / view.width - 1.0);
        u.pickNdc[1] = static_cast<float>(2.0 * (req.pixel.y() + 0.5) / view.height - 1.0);

        const auto f = rhi::ShaderResourceBinding::FragmentStage;
        auto srb = adopt(rhi->newShaderResourceBindings());
        srb->setBindings({rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(0, f, ubo, sizeof(Ubo)),
                          rhi::ShaderResourceBinding::sampledTexture(1, f, r->labels->labels.get(), d->nearest.get()),
                          rhi::ShaderResourceBinding::sampledTexture(2, f, r->labels->blocks.get(), d->nearest.get()),
                          rhi::ShaderResourceBinding::bufferLoad(3, f, r->palette.get())});
        if (!srb->create())
            continue;
        up->updateDynamicBuffer(ubo, static_cast<std::uint32_t>(srbs.size()) * d->stride, sizeof(u), &u);
        srbs.push_back(std::move(srb));

        res.entity = s.item->entity;
        res.priority = s.item->priority;
        res.world = s.item->world;
        res.worldInverse = *worldInverse;
        res.imageWorldToPatient = s.imageWorldToPatient;
        res.geometry = s.geometry;
        res.data = s.data;
        res.handle = s.item->labels;
        res.sourceVolume = s.item->sourceVolume;
        res.image = s.image;
        res.slice = slice;
        res.planeNormal = s.item->slice.normal;
        res.policy = options.policy;
        res.firstColumn = column;
        res.columns = columns;
        resolves.push_back(std::move(res));
        column += columns;
    }
    if (resolves.empty()) {
        req.commandBuffer->resourceUpdate(up);
        return false;
    }

    if (!d->pickPipeline) {
        auto p = adopt(rhi->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, d->pickVs}, {rhi::ShaderStage::Fragment, d->pickFs}});
        p->setVertexInputLayout({});
        p->setTargetBlends({rhi::GraphicsPipeline::TargetBlend{}, rhi::GraphicsPipeline::TargetBlend{},
                            rhi::GraphicsPipeline::TargetBlend{}});
        p->setShaderResourceBindings(srbs.front().get());
        p->setRenderPassDescriptor(d->target.renderPassDescriptor());
        if (!p->create()) {
            gfx.log().error("segmentation picking: pipeline creation failed");
            req.commandBuffer->resourceUpdate(up);
            return false;
        }
        d->pickPipeline = std::move(p);
    }

    rhi::CommandBuffer* cb = req.commandBuffer;
    cb->beginPass(d->target.renderTarget(), rhi::Color::fromRgbF(0, 0, 0, 0), {1.0f, 0}, up);
    cb->setGraphicsPipeline(d->pickPipeline.get());
    for (std::uint32_t i = 0; i < srbs.size(); ++i) {
        const Resolve& r = resolves[i];
        cb->setViewport({static_cast<float>(r.firstColumn), 0, static_cast<float>(r.columns), 1});
        cb->setScissor({static_cast<int>(r.firstColumn), 0, static_cast<int>(r.columns), 1});
        const rhi::CommandBuffer::DynamicOffset dyn{0, i * d->stride};
        cb->setShaderResources(srbs[i].get(), 1, &dyn);
        cb->draw(3);
    }
    cb->endPass();

    d->target.readBack(cb, [resolves = std::move(resolves), eye = view.cameraPosition, viewMatrix = view.viewMatrix,
                            ortho = view.projection.at(3, 3) == 1.0,
                            done = std::move(done)](const PickTarget::Texels& t) {
        std::vector<PickHit> hits;
        const Vec3 forward = normalized(Vec3{-viewMatrix.at(2, 0), -viewMatrix.at(2, 1), -viewMatrix.at(2, 2)});
        if (!t.failed) {
            const float* position = t.row<float>(0);
            const std::uint32_t* label = t.row<std::uint32_t>(1);
            const std::uint32_t* extra = t.row<std::uint32_t>(2);
            for (const Resolve& r : resolves) {
                for (std::uint32_t c = r.firstColumn; c < r.firstColumn + r.columns && c < t.columns; ++c) {
                    const float* p = position + 4 * c;
                    if (p[3] < 0.5f)
                        continue;
                    PickHit hit = resolveHit(r, {p[0], p[1], p[2]}, label + 4 * c, extra + 4 * c, eye, forward, ortho);
                    // Coincident surfaces (the same plane in two maps) must not be ordered by rounding.
                    for (const PickHit& above : hits)
                        if (above.entity != hit.entity && length(above.position - hit.position) < 1e-3)
                            hit.position = above.position;
                    hits.push_back(std::move(hit));
                }
            }
        }
        done(std::move(hits));
    });
    return true;
}

std::function<void(std::vector<PickHit>&)> SegmentationRenderer::pickPostProcessor(const RendererPickRequest& req)
{
    if (!req.query.segmentation.annotateVolumeHits || !d->labels || !any(req.query.targets & PickTargets::Volumes))
        return {};
    std::vector<Source> sources = gather(req.snapshot, req.view, *d->labels, d->images.get());
    if (sources.empty())
        return {};
    std::reverse(sources.begin(), sources.end());
    struct Candidate {
        Entity entity;
        VolumeHandle sourceVolume;
        LabelVolumeHandle handle;
        Mat4 worldToPatient;
        VolumeGeometry geometry;
        LabelSnapshot data;
    };
    std::vector<Candidate> candidates;
    for (const Source& s : sources)
        if (const auto toPatient = inverse(s.item->world))
            candidates.push_back({s.item->entity, s.item->sourceVolume, s.item->labels, *toPatient, s.geometry, s.data});

    return [candidates = std::move(candidates),
            includeTransparent = req.query.segmentation.includeTransparent](std::vector<PickHit>& hits) {
        for (PickHit& hit : hits) {
            auto* volume = std::get_if<VolumePickDetail>(&hit.detail);
            if (!volume)
                continue;
            for (const Candidate& c : candidates) {
                if (c.sourceVolume.isValid() ? !(c.sourceVolume == volume->volume) : c.entity != hit.entity)
                    continue;
                const Vec3 voxel = c.geometry.patientToVoxel(transformPoint(c.worldToPatient, hit.position));
                if (!c.geometry.containsIndex(voxel))
                    continue;
                VolumeLabelPick label;
                label.entity = c.entity;
                label.labelVolume = c.handle;
                label.voxel = voxel;
                label.revision = c.data.revision;
                const double v[3]{voxel.x, voxel.y, voxel.z};
                for (std::size_t a = 0; a < 3; ++a)
                    label.index[a] = std::clamp(static_cast<int>(std::floor(v[a] + 0.5)), 0, c.geometry.dims[a] - 1);
                const std::uint32_t id = c.data.volume->label(label.index[0], label.index[1], label.index[2]);
                if (id != 0) {
                    const SegmentationLabel l = c.data.table->resolve(id);
                    if (l.visible && l.pickable && (l.opacity > 0.0f || includeTransparent)) {
                        label.labelId = id;
                        label.name = l.name;
                    }
                }
                if (label.labelId != 0 || !volume->label)
                    volume->label = std::move(label);
                if (volume->label->labelId != 0)
                    break;
            }
        }
    };
}

bool isStale(const SegmentationPickDetail& detail, const ILabelVolumeProvider& labels)
{
    const LabelSnapshot now = labels.snapshot(detail.labelVolume);
    return !now || now.revision != detail.revision || now.tableRevision != detail.tableRevision;
}

} // namespace mvx
