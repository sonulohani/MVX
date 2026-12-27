// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/annotation/Annotation.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include <mvx/graphics/ShaderLoader.hpp>

#include "AnnotationPicker.hpp"
#include "ShaderRegistration.hpp"

namespace mvx {

namespace {

struct DrawUbo {
    float viewProj[16];
    float viewport[4];     // w, h, depth flag
    float anchorScale[4];  // anchor xyz, scale
    float light[4];        // direction to the light xyz, opacity
};

enum class Kind : std::uint8_t { Capsule, Surface };

struct PipelineKey {
    Kind kind;
    bool depthTest, depthWrite, blend;
    int samples;
    rhi::RenderPassDescriptor* rp;
    friend bool operator==(const PipelineKey&, const PipelineKey&) = default;
};
struct PipelineKeyHash {
    std::size_t operator()(const PipelineKey& k) const noexcept
    {
        std::size_t h = std::hash<const void*>{}(k.rp);
        h = h * 31 + static_cast<std::size_t>(k.samples);
        h = h * 31 + static_cast<std::size_t>(k.kind);
        h = h * 31 + (k.depthTest ? 1u : 0u) + (k.depthWrite ? 2u : 0u) + (k.blend ? 4u : 0u);
        return h;
    }
};

struct Draw {
    PipelineKey key;
    std::uint32_t uboOffset = 0;
    rhi::Buffer* vbo = nullptr;
    rhi::Buffer* ibo = nullptr;
    std::uint32_t first = 0;       ///< first instance (capsules) / first index (indexed) / first vertex
    std::uint32_t count = 0;       ///< instances / indices / vertices
    std::int32_t vertexOffset = 0;
};

/// Geometries bigger than this keep their own GPU buffers between frames; smaller ones are packed into
/// per-frame dynamic buffers.
constexpr std::size_t kCacheThreshold = 4096;
constexpr std::uint64_t kCacheLifetimeFrames = 240;

struct CachedGeometry {
    RhiPtr<rhi::Buffer> capsules, vertices, indices;
    std::uint64_t lastUsed = 0;
};

struct Arena {
    RhiPtr<rhi::Buffer> buffer;
    std::uint32_t capacityBytes = 0;
    bool ensure(rhi::Device* rhi, rhi::Buffer::UsageFlags usage, std::uint32_t bytes)
    {
        if (bytes == 0 || bytes <= capacityBytes)
            return true;
        const std::uint32_t want = std::max<std::uint32_t>(bytes, capacityBytes * 2);
        auto b = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, usage, want));
        if (!b->create())
            return false;
        buffer = std::move(b);
        capacityBytes = want;
        return true;
    }
};

std::uint32_t layerOf(std::uint32_t mask)
{
    return mask ? static_cast<std::uint32_t>(std::countr_zero(mask)) : 0u;
}

void setColumn(Mat4f& m, int col, float a, float b, float c, float d)
{
    m.m[std::size_t(col * 4 + 0)] = a;
    m.m[std::size_t(col * 4 + 1)] = b;
    m.m[std::size_t(col * 4 + 2)] = c;
    m.m[std::size_t(col * 4 + 3)] = d;
}

/// Pixel origin (x, y) of a view corner inset by `margin`.
std::pair<float, float> cornerOrigin(ViewCorner corner, float w, float h, float margin)
{
    const bool right = corner == ViewCorner::TopRight || corner == ViewCorner::BottomRight;
    const bool bottom = corner == ViewCorner::BottomLeft || corner == ViewCorner::BottomRight;
    return {right ? w - margin : margin, bottom ? h - margin : margin};
}

/// World units covered by one pixel at `p` (perspective: at its depth).
double worldPerPixel(const RenderView& v, const Vec3& p)
{
    const double proj11 = v.projection.at(1, 1);
    if (v.projection.at(3, 3) == 1.0)   // orthographic
        return 2.0 / (proj11 * v.height);
    const double depth = -transformPoint(v.viewMatrix, p).z;
    return 2.0 * std::max(depth, v.nearPlane) / (proj11 * v.height);
}

} // namespace

struct AnnotationRenderer::Impl {
    rhi::Shader capVs, capFs, surfVs, surfFs;
    RhiPtr<rhi::Buffer> ubo;
    RhiPtr<rhi::ShaderResourceBindings> srb;
    std::uint32_t uboStride = 0, uboCapacity = 0;
    Arena capArena, vtxArena, idxArena;
    std::unordered_map<std::uint64_t, CachedGeometry> cache;
    std::unordered_map<PipelineKey, RhiPtr<rhi::GraphicsPipeline>, PipelineKeyHash> pipelines;
    std::vector<Draw> draws;
    bool ready = false;
    AnnotationPicker picker;

    bool growUbo(rhi::Device* rhi, std::uint32_t count)
    {
        ubo = adopt(rhi->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, uboStride * count));
        if (!ubo->create())
            return false;
        uboCapacity = count;
        srb = adopt(rhi->newShaderResourceBindings());
        srb->setBindings({rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(
            0, rhi::ShaderResourceBinding::VertexStage | rhi::ShaderResourceBinding::FragmentStage, ubo.get(),
            sizeof(DrawUbo))});
        return srb->create();
    }

    rhi::GraphicsPipeline* pipelineFor(GraphicsContext& gfx, const PipelineKey& key)
    {
        if (auto it = pipelines.find(key); it != pipelines.end())
            return it->second.get();
        auto p = adopt(gfx.rhi()->newGraphicsPipeline());
        rhi::VertexInputLayout layout;
        if (key.kind == Kind::Capsule) {
            p->setShaderStages({{rhi::ShaderStage::Vertex, capVs}, {rhi::ShaderStage::Fragment, capFs}});
            layout.setBindings({{sizeof(AnnotationCapsule), rhi::VertexInputBinding::PerInstance}});
            layout.setAttributes({{0, 0, rhi::VertexInputAttribute::Float4, 0},
                                  {0, 1, rhi::VertexInputAttribute::Float4, 16},
                                  {0, 2, rhi::VertexInputAttribute::Float4, 32},
                                  {0, 3, rhi::VertexInputAttribute::UNormByte4, 48},
                                  {0, 4, rhi::VertexInputAttribute::Float, 52}});
        } else {
            p->setShaderStages({{rhi::ShaderStage::Vertex, surfVs}, {rhi::ShaderStage::Fragment, surfFs}});
            layout.setBindings({{sizeof(AnnotationVertex), rhi::VertexInputBinding::PerVertex}});
            layout.setAttributes({{0, 0, rhi::VertexInputAttribute::Float3, 0},
                                  {0, 1, rhi::VertexInputAttribute::Float3, 12},
                                  {0, 2, rhi::VertexInputAttribute::UNormByte4, 24}});
        }
        p->setVertexInputLayout(layout);
        p->setSampleCount(key.samples);
        p->setTopology(rhi::GraphicsPipeline::Triangles);
        p->setCullMode(rhi::GraphicsPipeline::None);
        p->setDepthTest(key.depthTest);
        p->setDepthWrite(key.depthWrite);
        p->setDepthOp(rhi::GraphicsPipeline::LessOrEqual);
        rhi::GraphicsPipeline::TargetBlend blend;
        blend.enable = key.blend;
        blend.srcColor = rhi::GraphicsPipeline::SrcAlpha;
        blend.dstColor = rhi::GraphicsPipeline::OneMinusSrcAlpha;
        blend.srcAlpha = rhi::GraphicsPipeline::One;
        blend.dstAlpha = rhi::GraphicsPipeline::OneMinusSrcAlpha;
        p->setTargetBlends({blend});
        p->setShaderResourceBindings(srb.get());
        p->setRenderPassDescriptor(key.rp);
        if (!p->create()) {
            gfx.log().error("AnnotationRenderer: graphics pipeline creation failed");
            return nullptr;
        }
        rhi::GraphicsPipeline* raw = p.get();
        pipelines.emplace(key, std::move(p));
        return raw;
    }

    template<class T>
    static RhiPtr<rhi::Buffer> uploadStatic(rhi::Device* rhi, rhi::ResourceUpdateBatch* up, rhi::Buffer::UsageFlags usage,
                                           const std::vector<T>& data)
    {
        if (data.empty())
            return {};
        auto b = adopt(rhi->newBuffer(rhi::Buffer::Static, usage, static_cast<std::uint32_t>(data.size() * sizeof(T))));
        if (!b->create())
            return {};
        up->uploadStaticBuffer(b.get(), data.data());
        return b;
    }
};

AnnotationRenderer::AnnotationRenderer() : d(std::make_unique<Impl>()) {}
AnnotationRenderer::~AnnotationRenderer() = default;

void AnnotationRenderer::initialize(GraphicsContext& gfx)
{
    registerAnnotationShaders();
    auto cv = loadShader("annotation_capsule.vert"), cf = loadShader("annotation_capsule.frag");
    auto sv = loadShader("annotation_surface.vert"), sf = loadShader("annotation_surface.frag");
    if (!cv || !cf || !sv || !sf) {
        gfx.log().error("AnnotationRenderer: built-in shaders are missing from the build");
        return;
    }
    d->capVs = cv.value();
    d->capFs = cf.value();
    d->surfVs = sv.value();
    d->surfFs = sf.value();
    rhi::Device* rhi = gfx.rhi();
    const int align = rhi->ubufAlignment();
    d->uboStride = static_cast<std::uint32_t>((sizeof(DrawUbo) + align - 1) / align * align);
    d->ready = d->growUbo(rhi, 32);
}

void AnnotationRenderer::releaseResources(GraphicsContext&)
{
    d->picker.release();
    d->pipelines.clear();
    d->cache.clear();
    d->capArena = {};
    d->vtxArena = {};
    d->idxArena = {};
    d->srb.reset();
    d->ubo.reset();
    d->uboCapacity = 0;
    d->draws.clear();
    d->ready = false;
}

void AnnotationRenderer::prepare(const RenderScene& scene, FramePrepareContext& ctx)
{
    d->draws.clear();
    if (!d->ready)
        return;
    const RenderView& view = ctx.view();
    GraphicsContext& gfx = ctx.graphics();
    rhi::Device* rhi = gfx.rhi();
    rhi::ResourceUpdateBatch* up = ctx.updates();

    std::vector<const AnnotationItem*> eligible;
    std::size_t capTotal = 0, vtxTotal = 0, idxTotal = 0;
    for (const AnnotationItem& item : scene.items<AnnotationItem>()) {
        if ((item.layerMask & view.layerMask) == 0 || !item.geometry || item.geometry->empty())
            continue;
        eligible.push_back(&item);
        const AnnotationGeometry& g = *item.geometry;
        if (g.capsules.size() <= kCacheThreshold)
            capTotal += g.capsules.size();
        if (g.vertices.size() <= kCacheThreshold && g.indices.size() <= 3 * kCacheThreshold) {
            vtxTotal += g.vertices.size();
            idxTotal += g.indices.size();
        }
    }
    if (eligible.empty())
        return;

    // Each item needs up to two uniform slots (surfaces and capsules).
    if (eligible.size() * 2 > d->uboCapacity &&
        !d->growUbo(rhi, static_cast<std::uint32_t>(std::max<std::size_t>(eligible.size() * 2, d->uboCapacity * 2)))) {
        gfx.log().error("AnnotationRenderer: cannot grow the uniform buffer");
        return;
    }
    if (!d->capArena.ensure(rhi, rhi::Buffer::VertexBuffer, static_cast<std::uint32_t>(capTotal * sizeof(AnnotationCapsule))) ||
        !d->vtxArena.ensure(rhi, rhi::Buffer::VertexBuffer, static_cast<std::uint32_t>(vtxTotal * sizeof(AnnotationVertex))) ||
        !d->idxArena.ensure(rhi, rhi::Buffer::IndexBuffer, static_cast<std::uint32_t>(idxTotal * sizeof(std::uint32_t)))) {
        gfx.log().error("AnnotationRenderer: cannot grow the geometry buffers");
        return;
    }

    const float w = static_cast<float>(view.width), h = static_cast<float>(view.height);
    std::uint32_t capCursor = 0, vtxCursor = 0, idxCursor = 0;
    std::uint32_t uboCursor = 0;

    auto makeUbo = [&](const AnnotationItem& item, bool depthFlag, float opacity) {
        DrawUbo u{};
        std::memcpy(u.viewProj, view.viewProjection.m.data(), sizeof(u.viewProj));
        u.viewport[0] = w;
        u.viewport[1] = h;
        u.viewport[2] = depthFlag ? 1.f : 0.f;
        u.anchorScale[3] = 1.f;
        u.light[0] = view.lighting.directionToLight.x;
        u.light[1] = view.lighting.directionToLight.y;
        u.light[2] = view.lighting.directionToLight.z;
        u.light[3] = opacity;
        switch (item.space) {
        case AnnotationSpace::World:
            break;
        case AnnotationSpace::ScreenScaled: {
            const Vec3 a{item.anchor.x, item.anchor.y, item.anchor.z};
            u.anchorScale[0] = item.anchor.x;
            u.anchorScale[1] = item.anchor.y;
            u.anchorScale[2] = item.anchor.z;
            u.anchorScale[3] = static_cast<float>(worldPerPixel(view, a) * item.pixelSize);
            break;
        }
        case AnnotationSpace::Screen: {
            const auto [ox, oy] = cornerOrigin(item.corner, w, h, item.marginPixels);
            Mat4f m;
            setColumn(m, 0, 2.f / w, 0, 0, 0);
            setColumn(m, 1, 0, 2.f / h, 0, 0);
            setColumn(m, 2, 0, 0, 0, 0);
            setColumn(m, 3, 2.f * ox / w - 1.f, 2.f * oy / h - 1.f, 0, 1);
            std::memcpy(u.viewProj, m.m.data(), sizeof(u.viewProj));
            break;
        }
        case AnnotationSpace::Corner: {
            const float s = item.pixelSize * 0.5f;
            const auto [ox, oy] = cornerOrigin(item.corner, w, h, item.marginPixels + s);
            const float cx = ox, cy = oy;   // the box centre: the corner inset by margin + half the size
            Mat4f m;
            const Mat4& vm = view.viewMatrix;
            auto R = [&](int r, int c) { return static_cast<float>(vm.at(r, c)); };
            const float kx = 2.f * s / w, ky = -2.f * s / h;
            // column-major: m[col*4+row]
            setColumn(m, 0, kx * R(0, 0), ky * R(1, 0), 0, 0);
            setColumn(m, 1, kx * R(0, 1), ky * R(1, 1), 0, 0);
            setColumn(m, 2, kx * R(0, 2), ky * R(1, 2), 0, 0);
            setColumn(m, 3, 2.f * cx / w - 1.f, 2.f * cy / h - 1.f, 0, 1);
            std::memcpy(u.viewProj, m.m.data(), sizeof(u.viewProj));
            break;
        }
        }
        const std::uint32_t offset = uboCursor * d->uboStride;
        up->updateDynamicBuffer(d->ubo.get(), offset, sizeof(DrawUbo), &u);
        ++uboCursor;
        return offset;
    };

    const std::uint64_t frame = ctx.frameIndex();
    for (const AnnotationItem* item : eligible) {
        const AnnotationGeometry& g = *item->geometry;
        const std::uint32_t layer = layerOf(item->layerMask);

        // ---- GPU buffers: cached for big geometries, per-frame arena for small ones -------------------
        rhi::Buffer* capBuf = nullptr;
        rhi::Buffer* vtxBuf = nullptr;
        rhi::Buffer* idxBuf = nullptr;
        std::uint32_t capFirst = 0, vtxFirst = 0, idxFirst = 0;
        const bool bigCaps = g.capsules.size() > kCacheThreshold;
        const bool bigSurf = g.vertices.size() > kCacheThreshold || g.indices.size() > 3 * kCacheThreshold;
        if (bigCaps || bigSurf) {
            CachedGeometry& cg = d->cache[g.id];
            cg.lastUsed = frame;
            if (bigCaps) {
                if (!cg.capsules)
                    cg.capsules = Impl::uploadStatic(rhi, up, rhi::Buffer::VertexBuffer, g.capsules);
                capBuf = cg.capsules.get();
            }
            if (bigSurf) {
                if (!cg.vertices) {
                    cg.vertices = Impl::uploadStatic(rhi, up, rhi::Buffer::VertexBuffer, g.vertices);
                    cg.indices = Impl::uploadStatic(rhi, up, rhi::Buffer::IndexBuffer, g.indices);
                }
                vtxBuf = cg.vertices.get();
                idxBuf = cg.indices.get();
            }
        }
        if (!bigCaps && !g.capsules.empty()) {
            up->updateDynamicBuffer(d->capArena.buffer.get(), capCursor * sizeof(AnnotationCapsule),
                                    static_cast<std::uint32_t>(g.capsules.size() * sizeof(AnnotationCapsule)),
                                    g.capsules.data());
            capBuf = d->capArena.buffer.get();
            capFirst = capCursor;
            capCursor += static_cast<std::uint32_t>(g.capsules.size());
        }
        if (!bigSurf && !g.vertices.empty()) {
            up->updateDynamicBuffer(d->vtxArena.buffer.get(), vtxCursor * sizeof(AnnotationVertex),
                                    static_cast<std::uint32_t>(g.vertices.size() * sizeof(AnnotationVertex)),
                                    g.vertices.data());
            vtxBuf = d->vtxArena.buffer.get();
            vtxFirst = vtxCursor;
            vtxCursor += static_cast<std::uint32_t>(g.vertices.size());
            if (!g.indices.empty()) {
                up->updateDynamicBuffer(d->idxArena.buffer.get(), idxCursor * sizeof(std::uint32_t),
                                        static_cast<std::uint32_t>(g.indices.size() * sizeof(std::uint32_t)),
                                        g.indices.data());
                idxBuf = d->idxArena.buffer.get();
                idxFirst = idxCursor;
                idxCursor += static_cast<std::uint32_t>(g.indices.size());
            }
        }

        const bool depthTested = item->depth == DepthMode::Test && item->space == AnnotationSpace::World;

        // ---- surfaces ---------------------------------------------------------------------------------
        if (vtxBuf && !g.vertices.empty()) {
            const bool opaque = item->opaqueSurface;
            Draw draw;
            draw.key = {Kind::Surface, opaque || depthTested, opaque, !opaque, ctx.sampleCount(), ctx.renderPassDescriptor()};
            draw.vbo = vtxBuf;
            draw.ibo = g.indices.empty() ? nullptr : idxBuf;
            if (draw.ibo) {
                draw.first = idxFirst;
                draw.count = static_cast<std::uint32_t>(g.indices.size());
                draw.vertexOffset = static_cast<std::int32_t>(vtxFirst);
            } else {
                draw.first = vtxFirst;
                draw.count = static_cast<std::uint32_t>(g.vertices.size());
            }
            draw.uboOffset = makeUbo(*item, opaque || depthTested, item->opacity);
            if (d->pipelineFor(gfx, draw.key)) {
                const auto index = static_cast<std::uint32_t>(d->draws.size());
                d->draws.push_back(draw);
                if (opaque)
                    ctx.submit(categories::Opaque, sortkey::opaque(layer, 0, 255, 0, 0.0), index);
                else
                    ctx.submit(categories::Annotation, sortkey::transparent(layer, item->priority, 0.0), index);
            }
        }
        // ---- capsules ---------------------------------------------------------------------------------
        if (capBuf && !g.capsules.empty()) {
            Draw draw;
            draw.key = {Kind::Capsule, depthTested, false, true, ctx.sampleCount(), ctx.renderPassDescriptor()};
            draw.vbo = capBuf;
            draw.first = capFirst;
            draw.count = static_cast<std::uint32_t>(g.capsules.size());
            draw.uboOffset = makeUbo(*item, depthTested, 1.f);
            if (d->pipelineFor(gfx, draw.key)) {
                const auto index = static_cast<std::uint32_t>(d->draws.size());
                d->draws.push_back(draw);
                ctx.submit(categories::Annotation, sortkey::transparent(layer, item->priority, 0.0), index);
            }
        }
    }

    for (auto it = d->cache.begin(); it != d->cache.end();)
        it = frame > it->second.lastUsed + kCacheLifetimeFrames ? d->cache.erase(it) : std::next(it);
}

std::uint64_t AnnotationRenderer::pickMemoryBytes() const { return d->picker.bytes(); }

bool AnnotationRenderer::pickHits(const RendererPickRequest& request, RendererPickHitsCallback done)
{
    return d->picker.record(request, std::move(done));
}

void AnnotationRenderer::render(RenderContext& ctx, const RenderQueue& queue)
{
    rhi::CommandBuffer* cb = ctx.commandBuffer();
    rhi::GraphicsPipeline* bound = nullptr;
    for (const RenderQueueEntry& e : queue.entries()) {
        if (e.payload >= d->draws.size())
            continue;
        const Draw& draw = d->draws[e.payload];
        const auto it = d->pipelines.find(draw.key);
        if (it == d->pipelines.end() || !draw.vbo)
            continue;
        if (bound != it->second.get()) {
            bound = it->second.get();
            cb->setGraphicsPipeline(bound);
        }
        const rhi::CommandBuffer::DynamicOffset dyn{0, draw.uboOffset};
        cb->setShaderResources(d->srb.get(), 1, &dyn);
        const rhi::CommandBuffer::VertexInput input(draw.vbo, 0);
        if (draw.key.kind == Kind::Capsule) {
            cb->setVertexInput(0, 1, &input);
            cb->draw(6, draw.count, 0, draw.first);
        } else if (draw.ibo) {
            cb->setVertexInput(0, 1, &input, draw.ibo, 0, rhi::CommandBuffer::IndexUInt32);
            cb->drawIndexed(draw.count, 1, draw.first, draw.vertexOffset, 0);
        } else {
            cb->setVertexInput(0, 1, &input);
            cb->draw(draw.count, 1, draw.first, 0);
        }
        ctx.countDraw();
    }
}

} // namespace mvx
