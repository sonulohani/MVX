// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "AnnotationPicker.hpp"

#include <algorithm>
#include <cstring>

#include <mvx/graphics/ShaderLoader.hpp>

#include "ShaderRegistration.hpp"

namespace mvx {

namespace {

constexpr std::uint64_t kKeptPicks = 256; ///< geometry not picked for this many picks is dropped

struct PickUbo {
    float viewProj[16];
    float viewport[4];
    float anchorScale[4];
    float params[4];
};

struct Item {
    Entity entity;
    std::shared_ptr<const AnnotationGeometry> geometry;
    PickPriority layer = PickPriority::Scene;
    int priority = 0;
    bool screenSpace = false;
};

/// The matrix of an item's space (as AnnotationRenderer draws it); fills anchorScale.
Mat4 itemViewProjection(const AnnotationItem& item, const RenderView& view, float anchorScale[4])
{
    Mat4 vp;
    for (std::size_t i = 0; i < 16; ++i)
        vp.m[i] = view.viewProjection.m[i];
    anchorScale[0] = anchorScale[1] = anchorScale[2] = 0.f;
    anchorScale[3] = 1.f;
    const double w = view.width, h = view.height;
    const bool right = item.corner == ViewCorner::TopRight || item.corner == ViewCorner::BottomRight;
    const bool bottom = item.corner == ViewCorner::BottomLeft || item.corner == ViewCorner::BottomRight;
    switch (item.space) {
    case AnnotationSpace::World:
        break;
    case AnnotationSpace::ScreenScaled: {
        const Vec3 a{item.anchor.x, item.anchor.y, item.anchor.z};
        double perPixel = 2.0 / (view.projection.at(1, 1) * h);
        if (view.projection.at(3, 3) != 1.0)
            perPixel *= std::max(-transformPoint(view.viewMatrix, a).z, view.nearPlane);
        anchorScale[0] = item.anchor.x;
        anchorScale[1] = item.anchor.y;
        anchorScale[2] = item.anchor.z;
        anchorScale[3] = static_cast<float>(perPixel * item.pixelSize);
        break;
    }
    case AnnotationSpace::Screen: {
        const double ox = right ? w - item.marginPixels : item.marginPixels;
        const double oy = bottom ? h - item.marginPixels : item.marginPixels;
        vp = Mat4{};
        vp.at(0, 0) = 2.0 / w;
        vp.at(1, 1) = 2.0 / h;
        vp.at(2, 2) = 0.0;
        vp.at(0, 3) = 2.0 * ox / w - 1.0;
        vp.at(1, 3) = 2.0 * oy / h - 1.0;
        break;
    }
    case AnnotationSpace::Corner: {
        const double s = item.pixelSize * 0.5;
        const double inset = item.marginPixels + s;
        const double cx = right ? w - inset : inset, cy = bottom ? h - inset : inset;
        vp = Mat4{};
        for (int c = 0; c < 3; ++c) {
            vp.at(0, c) = 2.0 * s / w * view.viewMatrix.at(0, c);
            vp.at(1, c) = -2.0 * s / h * view.viewMatrix.at(1, c);
            vp.at(2, c) = 0.0;
        }
        vp.at(0, 3) = 2.0 * cx / w - 1.0;
        vp.at(1, 3) = 2.0 * cy / h - 1.0;
        break;
    }
    }
    return vp;
}

std::pair<AnnotationPart, std::uint32_t> elementOf(const AnnotationGeometry& g, std::uint32_t primitive, bool triangle)
{
    // the last run starting at or before the primitive
    const auto after = std::upper_bound(g.elements.begin(), g.elements.end(), primitive,
                                        [triangle](std::uint32_t p, const AnnotationElementRun& r) {
                                            return p < (triangle ? r.firstTriangle : r.firstCapsule);
                                        });
    if (after == g.elements.begin())
        return {triangle ? AnnotationPart::Surface : g.capsulePart, primitive};
    return {std::prev(after)->part, std::prev(after)->element};
}

} // namespace

AnnotationPicker::Geometry* AnnotationPicker::upload(rhi::Device* rhi, rhi::ResourceUpdateBatch* up,
                                                     const AnnotationGeometry& g)
{
    Geometry& cached = m_geometry[g.id];
    cached.lastUsed = m_picks;
    if (cached.bytes != 0)
        return &cached;
    auto make = [&](rhi::Buffer::UsageFlags usage, const void* data, std::size_t bytes) -> RhiPtr<rhi::Buffer> {
        if (bytes == 0)
            return {};
        auto b = adopt(rhi->newBuffer(rhi::Buffer::Static, usage, static_cast<std::uint32_t>(bytes)));
        if (!b->create())
            return {};
        up->uploadStaticBuffer(b.get(), data);
        cached.bytes += bytes;
        return b;
    };
    cached.capsules = make(rhi::Buffer::VertexBuffer, g.capsules.data(), g.capsules.size() * sizeof(AnnotationCapsule));
    cached.vertices = make(rhi::Buffer::StorageBuffer, g.vertices.data(), g.vertices.size() * sizeof(AnnotationVertex));
    cached.indices = make(rhi::Buffer::StorageBuffer, g.indices.data(), g.indices.size() * sizeof(std::uint32_t));
    return &cached;
}

bool AnnotationPicker::record(const RendererPickRequest& req, RendererPickHitsCallback done)
{
    const RenderView& view = req.view;
    if (!req.commandBuffer || !done || !pickPixelInside(view, req.pixel))
        return false;
    std::vector<const AnnotationItem*> eligible;
    for (const AnnotationItem& item : req.snapshot.items<AnnotationItem>())
        if ((item.layerMask & view.layerMask) != 0 && item.geometry && !item.geometry->empty() &&
            eligible.size() < PickTarget::kMaxColumns)
            eligible.push_back(&item);
    if (eligible.empty())
        return false;
    GraphicsContext& gfx = req.graphics;
    rhi::Device* rhi = gfx.rhi();
    if (!m_fs.isValid()) {
        registerAnnotationShaders();
        auto cv = loadShader("annotation_pick_capsule.vert"), sv = loadShader("annotation_pick_surface.vert");
        auto fs = loadShader("annotation_pick.frag");
        if (!cv || !sv || !fs) {
            gfx.log().error("annotation picking: built-in shaders are missing from the build");
            return false;
        }
        m_capsuleVs = cv.value();
        m_surfaceVs = sv.value();
        m_fs = fs.value();
    }
    const auto count = static_cast<std::uint32_t>(eligible.size());
    if (!m_target.ensure(gfx, count, {rhi::Texture::RGBA32UI, rhi::Texture::RGBA32F}))
        return false;
    const int align = rhi->ubufAlignment();
    const auto stride = static_cast<std::uint32_t>((sizeof(PickUbo) + align - 1) / align * align);
    rhi::Buffer* ubo = m_ubos.acquire(rhi, stride * count * 2);
    if (!ubo)
        return false;

    ++m_picks;
    for (auto it = m_geometry.begin(); it != m_geometry.end();)
        it = m_picks > it->second.lastUsed + kKeptPicks ? m_geometry.erase(it) : std::next(it);

    struct Draw {
        const Geometry* geometry = nullptr;
        RhiPtr<rhi::ShaderResourceBindings> capsuleSrb, surfaceSrb;
        std::uint32_t capsuleOffset = 0, surfaceOffset = 0, capsules = 0, vertices = 0;
    };
    rhi::ResourceUpdateBatch* up = rhi->nextResourceUpdateBatch();
    std::vector<Draw> draws(count);
    std::vector<Item> items(count);
    const auto vs = rhi::ShaderResourceBinding::VertexStage;
    const Mat4 pickCrop = [&] {
        // the crop of pickViewProjection() alone, to apply to the matrix of any item space
        const double w = view.width, h = view.height;
        Mat4 crop;
        crop.at(0, 0) = w;
        crop.at(0, 3) = -w * (2.0 * (req.pixel.x() + 0.5) / w - 1.0);
        crop.at(1, 1) = h;
        crop.at(1, 3) = -h * (2.0 * (req.pixel.y() + 0.5) / h - 1.0);
        return crop;
    }();

    for (std::uint32_t i = 0; i < count; ++i) {
        const AnnotationItem& item = *eligible[i];
        const AnnotationGeometry& g = *item.geometry;
        const Geometry* cached = upload(rhi, up, g);
        Draw& draw = draws[i];
        draw.geometry = cached;

        PickUbo u{};
        const Mat4 vp = itemViewProjection(item, view, u.anchorScale);
        u.viewport[0] = static_cast<float>(view.width);
        u.viewport[1] = static_cast<float>(view.height);
        u.viewport[2] = static_cast<float>(req.pixel.x()) + 0.5f;
        u.viewport[3] = static_cast<float>(req.pixel.y()) + 0.5f;
        u.params[0] = std::clamp(req.query.annotationTolerancePixels, 0.0f, 64.0f);
        u.params[1] = g.indices.empty() ? 0.f : 1.f;

        auto put = [&](const Mat4& matrix, std::uint32_t offset) {
            const Mat4f f = toFloat(matrix);
            std::memcpy(u.viewProj, f.m.data(), sizeof u.viewProj);
            up->updateDynamicBuffer(ubo, offset, sizeof u, &u);
        };
        if (cached->capsules) {
            draw.capsuleOffset = 2 * i * stride;
            draw.capsules = static_cast<std::uint32_t>(g.capsules.size());
            put(vp, draw.capsuleOffset);
            draw.capsuleSrb = adopt(rhi->newShaderResourceBindings());
            draw.capsuleSrb->setBindings({rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(
                0, vs, ubo, sizeof(PickUbo))});
            if (!draw.capsuleSrb->create())
                draw.capsules = 0;
        }
        if (cached->vertices && item.opacity > 0.f) {
            draw.surfaceOffset = (2 * i + 1) * stride;
            draw.vertices = static_cast<std::uint32_t>(g.indices.empty() ? g.vertices.size() : g.indices.size());
            put(pickCrop * vp, draw.surfaceOffset);
            rhi::Buffer* indices = cached->indices ? cached->indices.get() : cached->vertices.get();
            draw.surfaceSrb = adopt(rhi->newShaderResourceBindings());
            draw.surfaceSrb->setBindings(
                {rhi::ShaderResourceBinding::uniformBufferWithDynamicOffset(0, vs, ubo, sizeof(PickUbo)),
                 rhi::ShaderResourceBinding::bufferLoad(1, vs, cached->vertices.get()),
                 rhi::ShaderResourceBinding::bufferLoad(2, vs, indices)});
            if (!draw.surfaceSrb->create())
                draw.vertices = 0;
        }

        const bool gizmo = std::any_of(g.elements.begin(), g.elements.end(), [](const AnnotationElementRun& r) {
            return r.part == AnnotationPart::GizmoHandle;
        });
        const bool tested = item.depth == DepthMode::Test && item.space == AnnotationSpace::World;
        items[i] = {item.entity, item.geometry,
                    gizmo ? PickPriority::Gizmo : tested ? PickPriority::Scene : PickPriority::Overlay, item.priority,
                    item.space == AnnotationSpace::Screen || item.space == AnnotationSpace::Corner};
    }

    auto pipeline = [&](const rhi::Shader& vertex, const rhi::VertexInputLayout& layout,
                        rhi::ShaderResourceBindings* srb) -> RhiPtr<rhi::GraphicsPipeline> {
        auto p = adopt(rhi->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, vertex}, {rhi::ShaderStage::Fragment, m_fs}});
        p->setVertexInputLayout(layout);
        p->setCullMode(rhi::GraphicsPipeline::None);
        p->setDepthTest(true);
        p->setDepthWrite(true);
        p->setDepthOp(rhi::GraphicsPipeline::LessOrEqual);
        p->setTargetBlends({rhi::GraphicsPipeline::TargetBlend{}, rhi::GraphicsPipeline::TargetBlend{}});
        p->setShaderResourceBindings(srb);
        p->setRenderPassDescriptor(m_target.renderPassDescriptor());
        if (!p->create()) {
            gfx.log().error("annotation picking: pipeline creation failed");
            return {};
        }
        return p;
    };
    for (const Draw& draw : draws) {
        if (!m_capsules && draw.capsules) {
            rhi::VertexInputLayout layout;
            layout.setBindings({{sizeof(AnnotationCapsule), rhi::VertexInputBinding::PerInstance}});
            layout.setAttributes({{0, 0, rhi::VertexInputAttribute::Float4, 0},
                                  {0, 1, rhi::VertexInputAttribute::Float4, 16},
                                  {0, 2, rhi::VertexInputAttribute::Float4, 32}});
            m_capsules = pipeline(m_capsuleVs, layout, draw.capsuleSrb.get());
        }
        if (!m_surfaces && draw.vertices)
            m_surfaces = pipeline(m_surfaceVs, {}, draw.surfaceSrb.get());
    }

    rhi::CommandBuffer* cb = req.commandBuffer;
    cb->beginPass(m_target.renderTarget(), rhi::Color::fromRgbF(0, 0, 0, 0), {1.0f, 0}, up);
    for (std::uint32_t i = 0; i < count; ++i) {
        const Draw& draw = draws[i];
        auto column = [&](rhi::GraphicsPipeline* p, rhi::ShaderResourceBindings* srb, std::uint32_t offset) {
            cb->setGraphicsPipeline(p);
            cb->setViewport({static_cast<float>(i), 0, 1, 1});
            cb->setScissor({static_cast<int>(i), 0, 1, 1});
            const rhi::CommandBuffer::DynamicOffset dyn{0, offset};
            cb->setShaderResources(srb, 1, &dyn);
        };
        if (draw.vertices && m_surfaces) { // surfaces first: strokes and markers lie on top of them
            column(m_surfaces.get(), draw.surfaceSrb.get(), draw.surfaceOffset);
            cb->draw(draw.vertices);
        }
        if (draw.capsules && m_capsules) {
            column(m_capsules.get(), draw.capsuleSrb.get(), draw.capsuleOffset);
            const rhi::CommandBuffer::VertexInput input(draw.geometry->capsules.get(), 0);
            cb->setVertexInput(0, 1, &input);
            cb->draw(3, draw.capsules);
        }
    }
    cb->endPass();

    // the point of the near plane under the pixel, for items without a place in the world
    Vec3 nearPoint{};
    {
        Mat4 vp;
        for (std::size_t i = 0; i < 16; ++i)
            vp.m[i] = view.viewProjection.m[i];
        if (const auto inv = inverse(vp)) {
            const Vec4 p = *inv * Vec4{2.0 * (req.pixel.x() + 0.5) / view.width - 1.0,
                                       2.0 * (req.pixel.y() + 0.5) / view.height - 1.0, 0.0, 1.0};
            nearPoint = {p.x / p.w, p.y / p.w, p.z / p.w};
        }
    }

    m_target.readBack(cb, [items = std::move(items), nearPoint, done = std::move(done)](const PickTarget::Texels& t) {
        std::vector<PickHit> hits;
        if (!t.failed) {
            const std::uint32_t* id = t.row<std::uint32_t>(0);
            const float* position = t.row<float>(1);
            for (std::size_t i = 0; i < items.size() && i < t.columns; ++i) {
                if (id[4 * i] == 0)
                    continue;
                const Item& item = items[i];
                const float* p = position + 4 * i;
                const auto [part, element] = elementOf(*item.geometry, id[4 * i] - 1, id[4 * i + 1] == 1);
                PickHit hit;
                hit.entity = item.entity;
                hit.surface = PickSurface::Annotation;
                hit.position = item.screenSpace ? nearPoint : Vec3{p[0], p[1], p[2]};
                hit.layer = item.layer;
                hit.priority = item.priority;
                hit.screenDistance = p[3];
                hit.detail = AnnotationPickDetail{part, element, p[3]};
                hits.push_back(std::move(hit));
            }
        }
        done(std::move(hits));
    });
    return true;
}

void AnnotationPicker::release()
{
    m_capsules.reset();
    m_surfaces.reset();
    m_geometry.clear();
    m_ubos.release();
    m_target.release();
    m_fs = {};
}

std::uint64_t AnnotationPicker::bytes() const noexcept
{
    std::uint64_t total = m_target.bytes() + m_ubos.bytes();
    for (const auto& [id, g] : m_geometry)
        total += g.bytes;
    return total;
}

} // namespace mvx
