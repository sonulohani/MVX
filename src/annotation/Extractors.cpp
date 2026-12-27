// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/annotation/Annotation.hpp>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <limits>

#include "GeometryBuilder.hpp"

namespace mvx {

std::shared_ptr<AnnotationGeometry> makeGeometry()
{
    static std::atomic<std::uint64_t> next{1};
    auto g = std::make_shared<AnnotationGeometry>();
    g->id = next.fetch_add(1, std::memory_order_relaxed);
    return g;
}

namespace {

using annotation::GeometryBuilder;
using annotation::scaled;
using annotation::vec3d;
using annotation::vec3f;
using annotation::withAlpha;

// Default drawing order of the primitives of one layer: surfaces below lines below markers below text.
constexpr int kPrioSurface = 0, kPrioLine = 10, kPrioCrosshair = 15, kPrioPoint = 20, kPrioMeasure = 25,
              kPrioText = 30, kPrioGizmo = 40, kPrioWidget = 50, kPrioHud = 60;

std::optional<AnnotationItem> finishItem(const ExtractContext& ctx, GeometryBuilder& gb, int priorityOffset,
                                         DepthMode depth = DepthMode::OnTop)
{
    if (gb.empty())
        return std::nullopt;
    AnnotationItem item;
    item.entity = ctx.entity;
    item.geometry = gb.finish();
    item.depth = depth;
    item.priority = 100 + priorityOffset;
    if (const auto* p = ctx.scene.tryGetComponent<RenderPropertiesComponent>(ctx.entity))
        item.priority += p->renderPriority;
    if (const auto* l = ctx.scene.tryGetComponent<RenderLayerComponent>(ctx.entity))
        item.layerMask = l->mask;
    return item;
}

Vec3f W(const ExtractContext& ctx, const Vec3& local) { return vec3f(transformPoint(ctx.world, local)); }
Vec3 Wd(const ExtractContext& ctx, const Vec3& local) { return transformPoint(ctx.world, local); }

/// Arrow head cone at `tip` pointing along `dir`.
void arrowHead(GeometryBuilder& gb, const Vec3& tip, const Vec3& dir, double headLength, double headRadius,
               const Vec4f& color)
{
    gb.cone(tip - dir * headLength, tip, headRadius, color);
}

Vec4f markerColor(const PointMarker& m, const PointViewComponent& c)
{
    return m.color.w > 0.f ? m.color : c.color;
}

void addMarker(GeometryBuilder& gb, const Vec3f& p, PointStyle style, const Vec4f& color, float size, float halo)
{
    const Vec4f haloColor{0.f, 0.f, 0.f, 0.65f * color.w};
    const float ringWidth = std::max(1.5f, size * 0.2f);
    switch (style) {
    case PointStyle::Disc:
        if (halo > 0.f)
            gb.disc(p, haloColor, size + 2.f * halo);
        gb.disc(p, color, size);
        break;
    case PointStyle::Ring:
        if (halo > 0.f)
            gb.disc(p, haloColor, size + 2.f * halo, ringWidth + 2.f * halo);
        gb.disc(p, color, size, ringWidth);
        break;
    case PointStyle::Target:
        if (halo > 0.f)
            gb.disc(p, haloColor, size + 2.f * halo, ringWidth + 2.f * halo);
        gb.disc(p, color, size, ringWidth);
        gb.disc(p, color, size * 0.32f);
        break;
    case PointStyle::Cross: {
        const float h = size * 0.5f, w = std::max(2.f, size * 0.2f);
        if (halo > 0.f) {
            gb.capsule(p, p, haloColor, w + 2.f * halo, 0, 0, -h - halo, 0, h + halo, 0);
            gb.capsule(p, p, haloColor, w + 2.f * halo, 0, 0, 0, -h - halo, 0, h + halo);
        }
        gb.capsule(p, p, color, w, 0, 0, -h, 0, h, 0);
        gb.capsule(p, p, color, w, 0, 0, 0, -h, 0, h);
        break;
    }
    }
}

[[nodiscard]] Vec3 anyPerpendicular(const Vec3& n)
{
    const Vec3 t = std::abs(n.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
    return normalized(cross(n, t));
}

/// Centre of the band `t` (0..1) falls in, for `bands` > 1 equal bands; t unchanged otherwise.
float quantizeBand(float t, int bands)
{
    if (bands <= 1)
        return t;
    const float clamped = std::clamp(t, 0.f, 1.f);
    const float band = std::min(std::floor(clamped * float(bands)), float(bands - 1));
    return (band + 0.5f) / float(bands);
}

double polylineLength(const std::vector<Vec3>& p)
{
    double l = 0;
    for (std::size_t i = 1; i < p.size(); ++i)
        l += length(p[i] - p[i - 1]);
    return l;
}

} // namespace

// ---------------------------------------------------------------------------------------------- measurements

std::optional<double> measurementValue(const MeasurementViewComponent& m, const Mat4& world)
{
    std::vector<Vec3> p;
    p.reserve(m.points.size());
    for (const Vec3& q : m.points)
        p.push_back(transformPoint(world, q));
    switch (m.type) {
    case MeasurementType::Distance:
        if (p.size() < 2)
            return std::nullopt;
        return length(p[1] - p[0]);
    case MeasurementType::Angle: {
        if (p.size() < 3)
            return std::nullopt;
        const Vec3 a = p[0] - p[1], b = p[2] - p[1];
        const double la = length(a), lb = length(b);
        if (la <= 0 || lb <= 0)
            return 0.0;
        return degrees(std::acos(std::clamp(dot(a, b) / (la * lb), -1.0, 1.0)));
    }
    case MeasurementType::PolylineLength:
        if (p.size() < 2)
            return std::nullopt;
        return polylineLength(p);
    case MeasurementType::Area: {
        if (p.size() < 3)
            return std::nullopt;
        Vec3 sum;
        for (std::size_t i = 1; i + 1 < p.size(); ++i)
            sum = sum + cross(p[i] - p[0], p[i + 1] - p[0]);
        return 0.5 * length(sum);
    }
    }
    return std::nullopt;
}

std::string measurementText(const MeasurementViewComponent& m, const Mat4& world)
{
    const auto v = measurementValue(m, world);
    if (!v)
        return {};
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", std::clamp(m.decimals, 0, 6), *v);
    std::string s = m.prefix + buf;
    switch (m.type) {
    case MeasurementType::Angle: s += "\xC2\xB0"; break;
    case MeasurementType::Area: s += " mm\xC2\xB2"; break;
    default: s += " mm"; break;
    }
    return s;
}

std::pair<float, float> measureText(const std::string& text, float sizePixels)
{
    const auto ext = annotation::textExtent(annotation::decodeUtf8(text));
    const float s = sizePixels / annotation::kGlyphHeight;
    return {ext.width * s, ext.height * s};
}

namespace annotation_extractors {

std::optional<AnnotationItem> point(const Ctx& ctx, const PointViewComponent& c)
{
    GeometryBuilder gb;
    for (std::size_t i = 0; i < c.points.size(); ++i) {
        const PointMarker& m = c.points[i];
        gb.element(AnnotationPart::Point, i);
        addMarker(gb, W(ctx, m.position), c.style, markerColor(m, c), c.sizePixels, c.haloPixels);
    }
    if (c.showLabels)
        for (std::size_t i = 0; i < c.points.size(); ++i)
            if (const PointMarker& m = c.points[i]; !m.label.empty())
                gb.element(AnnotationPart::Point, i),
                gb.text(W(ctx, m.position), m.label, c.labelColor, c.labelSizePixels, HAlign::Left, VAlign::Bottom,
                        c.sizePixels * 0.5f + 4.f, -(c.sizePixels * 0.5f + 2.f), c.labelBackground, 3.f);
    return finishItem(ctx, gb, kPrioPoint, c.depth);
}

std::optional<AnnotationItem> line(const Ctx& ctx, const LineViewComponent& c)
{
    GeometryBuilder gb;
    const Vec3 a = Wd(ctx, c.start), b = Wd(ctx, c.end);
    const Vec3 dir = normalized(b - a);
    gb.element(AnnotationPart::Segment, 0);
    gb.capsule(vec3f(a - dir * c.extendStartMm), vec3f(b + dir * c.extendEndMm), c.color, c.widthPixels, 0.f,
               c.dashPixels);
    if (c.showEndpoints) {
        gb.element(AnnotationPart::Point, 0);
        gb.disc(vec3f(a), {0, 0, 0, 0.6f * c.color.w}, c.endpointSizePixels + 3.f);
        gb.disc(vec3f(a), c.color, c.endpointSizePixels);
        gb.element(AnnotationPart::Point, 1);
        gb.disc(vec3f(b), {0, 0, 0, 0.6f * c.color.w}, c.endpointSizePixels + 3.f);
        gb.disc(vec3f(b), c.color, c.endpointSizePixels);
    }
    gb.element(AnnotationPart::Stroke, 0);
    if (!c.label.empty())
        gb.text(vec3f((a + b) * 0.5), c.label, colors::kWhite, c.labelSizePixels, HAlign::Center, VAlign::Bottom, 0.f,
                -(c.widthPixels * 0.5f + 5.f), c.labelBackground, 3.f);
    return finishItem(ctx, gb, kPrioLine, c.depth);
}

std::optional<AnnotationItem> polyline(const Ctx& ctx, const PolylineViewComponent& c)
{
    if (c.points.size() < 2)
        return std::nullopt;
    GeometryBuilder gb;
    std::vector<Vec3f> pts;
    std::vector<Vec3> world;
    pts.reserve(c.points.size());
    for (const Vec3& p : c.points) {
        world.push_back(Wd(ctx, p));
        pts.push_back(vec3f(world.back()));
    }
    gb.polyline(pts, c.closed, c.color, c.widthPixels, c.dashPixels, true);
    if (c.showVertices)
        for (std::size_t i = 0; i < pts.size(); ++i) {
            const Vec3f& p = pts[i];
            gb.element(AnnotationPart::Point, i);
            gb.disc(p, {0, 0, 0, 0.6f * c.color.w}, c.vertexSizePixels + 3.f);
            gb.disc(p, c.color, c.vertexSizePixels);
        }
    if (c.showDirection && !c.closed) {
        const Vec3 tip = world.back();
        const Vec3 dir = normalized(tip - world[world.size() - 2]);
        const double len = std::clamp(0.08 * polylineLength(world), 2.0, 12.0);
        gb.element(AnnotationPart::Segment, world.size() - 2);
        arrowHead(gb, tip, dir, len, len * 0.4, c.color);
    }
    return finishItem(ctx, gb, kPrioLine, c.depth);
}

std::optional<AnnotationItem> plane(const Ctx& ctx, const PlaneViewComponent& c)
{
    const Vec3 n = normalized(c.normal);
    if (length(n) == 0 || c.width <= 0 || c.height <= 0)
        return std::nullopt;
    Vec3 up = c.up - n * dot(c.up, n);
    up = length(up) < 1e-9 ? anyPerpendicular(n) : normalized(up);
    const Vec3 right = cross(up, n);
    const Vec3 hx = right * (c.width * 0.5), hy = up * (c.height * 0.5);
    auto corner = [&](double sx, double sy) { return Wd(ctx, c.center + hx * sx + hy * sy); };
    const Vec3 p00 = corner(-1, -1), p10 = corner(1, -1), p11 = corner(1, 1), p01 = corner(-1, 1);

    GeometryBuilder gb;
    const Vec3f zero{0, 0, 0};
    gb.element(AnnotationPart::Surface, 0);
    if (c.fillColor.w > 0.f)
        gb.quad(vec3f(p00), vec3f(p10), vec3f(p11), vec3f(p01), zero, c.fillColor);
    gb.element(AnnotationPart::Stroke, 0);
    if (c.gridLines > 0) {
        const Vec4f grid = withAlpha(c.borderColor, c.borderColor.w * 0.55f);
        for (int i = 1; i <= c.gridLines; ++i) {
            const double t = -1.0 + 2.0 * i / (c.gridLines + 1);
            gb.capsule(vec3f(corner(t, -1)), vec3f(corner(t, 1)), grid, 1.f);
            gb.capsule(vec3f(corner(-1, t)), vec3f(corner(1, t)), grid, 1.f);
        }
    }
    if (c.borderWidthPixels > 0.f)
        gb.polyline({vec3f(p00), vec3f(p10), vec3f(p11), vec3f(p01)}, true, c.borderColor, c.borderWidthPixels, 0.f, true);
    gb.element(AnnotationPart::Stroke, 0);
    if (c.showNormal) {
        const double len = c.normalLengthMm > 0 ? c.normalLengthMm : 0.25 * std::min(c.width, c.height);
        const Vec3 a = Wd(ctx, c.center);
        const Vec3 tip = Wd(ctx, c.center + n * len);
        const Vec3 dir = normalized(tip - a);
        const double head = len * 0.25;
        gb.capsule(vec3f(a), vec3f(tip - dir * head), c.borderColor, std::max(2.f, c.borderWidthPixels));
        arrowHead(gb, tip, dir, head, head * 0.4, c.borderColor);
    }
    return finishItem(ctx, gb, kPrioSurface, c.depth);
}

std::optional<AnnotationItem> arrow(const Ctx& ctx, const ArrowViewComponent& c)
{
    const Vec3 a = Wd(ctx, c.start), b = Wd(ctx, c.end);
    const double len = length(b - a);
    if (len <= 1e-9)
        return std::nullopt;
    const Vec3 dir = (b - a) * (1.0 / len);
    const double head = c.headLengthMm > 0 ? std::min(c.headLengthMm, len * 0.5) : std::min(0.18 * len, 25.0);
    const double radius = c.headRadiusMm > 0 ? c.headRadiusMm : 0.4 * head;
    GeometryBuilder gb;
    const Vec3 s0 = c.doubleEnded ? a + dir * head : a;
    gb.element(AnnotationPart::Segment, 0);
    gb.capsule(vec3f(s0), vec3f(b - dir * head), c.color, c.shaftWidthPixels);
    arrowHead(gb, b, dir, head, radius, c.color);
    if (c.doubleEnded)
        arrowHead(gb, a, -dir, head, radius, c.color);
    gb.element(AnnotationPart::Stroke, 0);
    if (!c.label.empty())
        gb.text(vec3f((a + b) * 0.5), c.label, colors::kWhite, c.labelSizePixels, HAlign::Center, VAlign::Bottom, 0.f,
                -(c.shaftWidthPixels * 0.5f + 6.f), c.labelBackground, 3.f);
    return finishItem(ctx, gb, kPrioLine, c.depth);
}

std::optional<AnnotationItem> text(const Ctx& ctx, const TextViewComponent& c)
{
    if (c.text.empty())
        return std::nullopt;
    GeometryBuilder gb;
    gb.element(AnnotationPart::Stroke, 0);
    if (c.screenSpace) {
        const bool right = c.corner == ViewCorner::TopRight || c.corner == ViewCorner::BottomRight;
        const bool bottom = c.corner == ViewCorner::BottomLeft || c.corner == ViewCorner::BottomRight;
        gb.text({0, 0, 0}, c.text, c.color, c.sizePixels, right ? HAlign::Right : HAlign::Left,
                bottom ? VAlign::Bottom : VAlign::Top, c.offsetX, c.offsetY, c.background, c.paddingPixels);
        auto item = finishItem(ctx, gb, kPrioHud, DepthMode::OnTop);
        if (item) {
            item->space = AnnotationSpace::Screen;
            item->corner = c.corner;
            item->marginPixels = c.marginPixels;
        }
        return item;
    }
    gb.text(W(ctx, c.position), c.text, c.color, c.sizePixels, c.hAlign, c.vAlign, c.offsetX, c.offsetY, c.background,
            c.paddingPixels);
    return finishItem(ctx, gb, kPrioText, c.depth);
}

std::optional<AnnotationItem> pointCloud(const Ctx& ctx, const PointCloudViewComponent& c)
{
    if (c.positions.empty())
        return std::nullopt;
    GeometryBuilder gb;
    auto& caps = gb.geometry().capsules;
    gb.geometry().capsulePart = AnnotationPart::Point; // element i is point i
    caps.reserve(c.positions.size());
    float lo = c.rangeMin, hi = c.rangeMax;
    const bool useScalars = c.scalars.size() == c.positions.size() && c.colors.size() != c.positions.size();
    if (useScalars && !(hi > lo)) {
        lo = std::numeric_limits<float>::max();
        hi = std::numeric_limits<float>::lowest();
        for (const float s : c.scalars)
            if (std::isfinite(s)) {
                lo = std::min(lo, s);
                hi = std::max(hi, s);
            }
        if (!(hi > lo)) {
            lo = 0;
            hi = 1;
        }
    }
    const bool perColor = c.colors.size() == c.positions.size();
    for (std::size_t i = 0; i < c.positions.size(); ++i) {
        Vec4f col = c.color;
        if (perColor)
            col = c.colors[i];
        else if (useScalars) {
            col = colormapColor(c.colormap, (c.scalars[i] - lo) / (hi - lo));
            col.w = c.color.w;
        }
        const Vec3f p = vec3f(transformPoint(ctx.world, vec3d(c.positions[i])));
        gb.disc(p, col, c.sizePixels);
    }
    return finishItem(ctx, gb, kPrioPoint, c.depth);
}

std::optional<AnnotationItem> scalarField(const Ctx& ctx, const ScalarFieldViewComponent& c)
{
    if (!c.mesh || c.mesh->positions.empty() || c.mesh->indices.empty() || c.scalars.size() != c.mesh->positions.size())
        return std::nullopt;
    const TriangleMesh& mesh = *c.mesh;
    float lo = c.rangeMin, hi = c.rangeMax;
    if (!(hi > lo)) {
        lo = std::numeric_limits<float>::max();
        hi = std::numeric_limits<float>::lowest();
        for (const float s : c.scalars)
            if (std::isfinite(s)) {
                lo = std::min(lo, s);
                hi = std::max(hi, s);
            }
        if (!(hi > lo)) {
            lo = 0;
            hi = 1;
        }
    }
    TriangleMesh withNormals;
    const std::vector<Vec3f>* normals = &mesh.normals;
    if (mesh.normals.size() != mesh.positions.size()) {
        withNormals = mesh;
        withNormals.computeNormals();
        normals = &withNormals.normals;
    }
    GeometryBuilder gb;
    auto& g = gb.geometry();
    g.vertices.reserve(mesh.positions.size());
    const float alpha = 1.f;
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        Vec4f col = c.nanColor;
        if (std::isfinite(c.scalars[i])) {
            float t = (c.scalars[i] - lo) / (hi - lo);
            col = colormapColor(c.colormap, quantizeBand(t, c.bands));
        }
        col.w = alpha;
        const Vec3 wp = transformPoint(ctx.world, vec3d(mesh.positions[i]));
        const Vec3 wn = normalized(transformVector(ctx.world, vec3d((*normals)[i])));
        gb.vertex(vec3f(wp), vec3f(wn), col);
    }
    g.indices = mesh.indices;
    auto item = finishItem(ctx, gb, kPrioSurface, DepthMode::Test);
    if (item) {
        item->opacity = std::clamp(c.opacity, 0.f, 1.f);
        item->opaqueSurface = item->opacity >= 0.999f;
    }
    return item;
}

std::optional<AnnotationItem> scalarFieldLegend(const Ctx& ctx, const ScalarFieldViewComponent& c)
{
    if (!c.showLegend || !c.mesh || c.scalars.size() != c.mesh->positions.size())
        return std::nullopt;
    float lo = c.rangeMin, hi = c.rangeMax;
    if (!(hi > lo)) {
        lo = std::numeric_limits<float>::max();
        hi = std::numeric_limits<float>::lowest();
        for (const float s : c.scalars)
            if (std::isfinite(s)) {
                lo = std::min(lo, s);
                hi = std::max(hi, s);
            }
        if (!(hi > lo)) {
            lo = 0;
            hi = 1;
        }
    }
    const bool right = c.legendCorner == ViewCorner::TopRight || c.legendCorner == ViewCorner::BottomRight;
    const bool bottom = c.legendCorner == ViewCorner::BottomLeft || c.legendCorner == ViewCorner::BottomRight;
    constexpr float barW = 16.f, barH = 180.f;
    const float x1 = right ? 0.f : barW, x0 = x1 - barW;                // bar spans x0..x1 around the corner
    const float y1 = bottom ? 0.f : barH, y0 = y1 - barH;               // y0 (top) .. y1 (bottom)
    const float labelH = c.legendLabelPixels;
    GeometryBuilder gb;
    gb.element(AnnotationPart::Stroke, 0);
    const Vec3f zero{0, 0, 0};
    constexpr int steps = 48;
    for (int i = 0; i < steps; ++i) {
        const float ta = 1.f - float(i) / steps, tb = 1.f - float(i + 1) / steps;   // top = max
        const float ya = y0 + barH * float(i) / steps, yb = y0 + barH * float(i + 1) / steps + 0.5f;
        float tm = (ta + tb) * 0.5f;
        const Vec4f col = colormapColor(c.colormap, quantizeBand(tm, c.bands));
        gb.quad({x0, ya, 0}, {x1, ya, 0}, {x1, yb, 0}, {x0, yb, 0}, zero, col);
    }
    gb.polyline({{x0, y0, 0}, {x1, y0, 0}, {x1, y1, 0}, {x0, y1, 0}}, true, {1, 1, 1, 0.8f}, 1.f);
    const HAlign labelAlign = right ? HAlign::Right : HAlign::Left;
    const float lx = right ? x0 - 6.f : x1 + 6.f;
    auto label = [&](float value, float y) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.1f", value);
        gb.text({0, 0, 0}, buf, colors::kWhite, labelH, labelAlign, VAlign::Middle, lx, y, {0, 0, 0, 0.45f}, 2.f);
    };
    label(hi, y0 + labelH * 0.5f);
    label((lo + hi) * 0.5f, (y0 + y1) * 0.5f);
    label(lo, y1 - labelH * 0.5f);
    std::string title = c.legendTitle;
    if (!c.unit.empty())
        title += (title.empty() ? "" : " ") + std::string("[") + c.unit + "]";
    if (!title.empty())
        gb.text({0, 0, 0}, title, colors::kWhite, labelH, right ? HAlign::Right : HAlign::Left, VAlign::Bottom,
                right ? x1 : x0, y0 - 8.f, {0, 0, 0, 0.45f}, 2.f);
    auto item = finishItem(ctx, gb, kPrioHud, DepthMode::OnTop);
    if (item) {
        item->space = AnnotationSpace::Screen;
        item->corner = c.legendCorner;
        item->marginPixels = 18.f;
    }
    return item;
}

std::optional<AnnotationItem> gizmo(const Ctx& ctx, const TransformGizmoComponent& c)
{
    // Geometry in units of sizePixels around the anchor, oriented by c.orientation.
    GeometryBuilder gb;
    const Vec3 axes[3] = {rotate(c.orientation, {1, 0, 0}), rotate(c.orientation, {0, 1, 0}),
                          rotate(c.orientation, {0, 0, 1})};
    const Vec4f base[3] = {{0.95f, 0.25f, 0.25f, 1.f}, {0.35f, 0.85f, 0.30f, 1.f}, {0.30f, 0.50f, 1.0f, 1.f}};
    const Vec4f hot{1.f, 0.9f, 0.25f, 1.f};
    auto isOn = [&](GizmoHandle h, int axis) {
        const GizmoHandle ax = axis == 0 ? GizmoHandle::X : (axis == 1 ? GizmoHandle::Y : GizmoHandle::Z);
        return h == ax;
    };
    auto planeOn = [&](GizmoHandle h, int a, int b) {
        const int lo = std::min(a, b), hi = std::max(a, b);
        return h == (lo == 0 && hi == 1 ? GizmoHandle::XY : (lo == 0 && hi == 2 ? GizmoHandle::XZ : GizmoHandle::YZ));
    };
    auto colorOf = [&](int axis) {
        if (isOn(c.active, axis) || isOn(c.hovered, axis))
            return hot;
        return base[axis];
    };
    const Vec3f zero{0, 0, 0};
    for (int i = 0; i < 3; ++i) {
        const Vec3 a = axes[i];
        const Vec4f col = colorOf(i);
        const bool hi = isOn(c.active, i) || isOn(c.hovered, i);
        const GizmoHandle handle = i == 0 ? GizmoHandle::X : (i == 1 ? GizmoHandle::Y : GizmoHandle::Z);
        gb.element(AnnotationPart::GizmoHandle, static_cast<std::size_t>(handle));
        switch (c.mode) {
        case GizmoMode::Translate: {
            gb.capsule(vec3f(a * 0.12), vec3f(a * 0.80), col, hi ? 4.5f : 3.f);
            gb.cone(a * 0.80, a * 1.0, 0.055, col);
            const int j = (i + 1) % 3, k = (i + 2) % 3;
            const bool on = planeOn(c.active, j, k) || planeOn(c.hovered, j, k);
            // plane handle between the other two axes (i is its normal)
            if (i == 0 || i == 1 || i == 2) {
                const Vec4f pc = on ? withAlpha(hot, 0.55f) : withAlpha(base[i], 0.32f);
                const Vec3 u = axes[j] * 0.30, v = axes[k] * 0.30, o = axes[j] * 0.25 + axes[k] * 0.25;
                const GizmoHandle planeHandle = i == 0 ? GizmoHandle::YZ : (i == 1 ? GizmoHandle::XZ : GizmoHandle::XY);
                gb.element(AnnotationPart::GizmoHandle, static_cast<std::size_t>(planeHandle));
                gb.quad(vec3f(o), vec3f(o + u), vec3f(o + u + v), vec3f(o + v), zero, pc);
            }
            break;
        }
        case GizmoMode::Rotate: {
            const Vec3 u = axes[(i + 1) % 3], v = axes[(i + 2) % 3];
            std::vector<Vec3f> ring;
            constexpr int n = 64;
            for (int s = 0; s < n; ++s) {
                const double t = 2.0 * kPi * s / n;
                ring.push_back(vec3f((u * std::cos(t) + v * std::sin(t)) * 0.85));
            }
            gb.polyline(ring, true, col, hi ? 4.5f : 3.f);
            break;
        }
        case GizmoMode::Scale: {
            gb.capsule(vec3f(a * 0.12), vec3f(a * 0.85), col, hi ? 4.5f : 3.f);
            const double h = 0.055;
            gb.box(a * 0.93, a * h, axes[(i + 1) % 3] * h, axes[(i + 2) % 3] * h, col);
            break;
        }
        }
    }
    const bool centerHot = c.active == GizmoHandle::Center || c.hovered == GizmoHandle::Center;
    gb.element(AnnotationPart::GizmoHandle, static_cast<std::size_t>(GizmoHandle::Center));
    if (c.mode == GizmoMode::Scale)
        gb.box({0, 0, 0}, axes[0] * 0.07, axes[1] * 0.07, axes[2] * 0.07, centerHot ? hot : Vec4f{0.85f, 0.85f, 0.85f, 1.f});
    else
        gb.disc(zero, centerHot ? hot : Vec4f{0.9f, 0.9f, 0.9f, 0.9f}, centerHot ? 12.f : 9.f);
    auto item = finishItem(ctx, gb, kPrioGizmo, DepthMode::OnTop);
    if (item) {
        item->space = AnnotationSpace::ScreenScaled;
        item->anchor = vec3f(c.position);
        item->pixelSize = c.sizePixels;
    }
    return item;
}

std::optional<AnnotationItem> orientationMarker(const Ctx& ctx, const OrientationMarkerComponent& c)
{
    GeometryBuilder gb;
    const Vec4f col[3] = {{0.95f, 0.30f, 0.30f, 1.f}, {0.35f, 0.85f, 0.35f, 1.f}, {0.40f, 0.60f, 1.0f, 1.f}};
    const char* lps[3][2] = {{"L", "R"}, {"P", "A"}, {"S", "I"}};   // +axis, -axis
    const char* ras[3][2] = {{"R", "L"}, {"A", "P"}, {"S", "I"}};
    const auto& names = c.frame == AnatomicalFrame::LPS ? lps : ras;
    gb.element(AnnotationPart::Stroke, 0);
    // faint disc behind the widget
    gb.disc({0, 0, 0}, {0, 0, 0, 0.22f}, c.sizePixels);
    for (int i = 0; i < 3; ++i) {
        Vec3 dir;
        (i == 0 ? dir.x : (i == 1 ? dir.y : dir.z)) = 1.0;
        const Vec3f pos = vec3f(dir * 0.55), neg = vec3f(dir * -0.55);
        gb.capsule({0, 0, 0}, neg, withAlpha(col[i], 0.40f), c.axisWidthPixels);
        gb.capsule({0, 0, 0}, pos, col[i], c.axisWidthPixels);
        gb.disc(pos, col[i], c.axisWidthPixels + 3.f);
        if (c.showLetters) {
            gb.text(vec3f(dir * 0.80), names[i][0], scaled(col[i], 1.1f), c.letterSizePixels, HAlign::Center,
                    VAlign::Middle, 0, 0, {0, 0, 0, 0}, 0);
            gb.text(vec3f(dir * -0.80), names[i][1], withAlpha(col[i], 0.6f), c.letterSizePixels * 0.9f,
                    HAlign::Center, VAlign::Middle, 0, 0, {0, 0, 0, 0}, 0);
        }
    }
    auto item = finishItem(ctx, gb, kPrioWidget);
    if (item) {
        item->space = AnnotationSpace::Corner;
        item->corner = c.corner;
        item->pixelSize = c.sizePixels;
        item->marginPixels = c.marginPixels;
    }
    return item;
}

std::optional<AnnotationItem> measurement(const Ctx& ctx, const MeasurementViewComponent& c)
{
    const auto value = measurementValue(c, ctx.world);
    if (!value)
        return std::nullopt;
    std::vector<Vec3> p;
    for (const Vec3& q : c.points)
        p.push_back(Wd(ctx, q));
    GeometryBuilder gb;
    const Vec4f halo{0, 0, 0, 0.6f * c.color.w};
    auto vertexDots = [&](const std::vector<Vec3>& pts) {
        if (!c.showPoints)
            return;
        for (std::size_t i = 0; i < pts.size(); ++i) {
            const Vec3& q = pts[i];
            gb.element(AnnotationPart::Point, i);
            gb.disc(vec3f(q), halo, 11.f);
            gb.disc(vec3f(q), c.color, 8.f);
        }
    };
    Vec3 labelAt;
    float labelDy = -12.f;
    VAlign labelV = VAlign::Bottom;
    switch (c.type) {
    case MeasurementType::Distance:
        gb.element(AnnotationPart::Segment, 0);
        gb.capsule(vec3f(p[0]), vec3f(p[1]), c.color, c.widthPixels);
        vertexDots({p[0], p[1]});
        labelAt = (p[0] + p[1]) * 0.5;
        break;
    case MeasurementType::PolylineLength: {
        std::vector<Vec3f> pts;
        for (const Vec3& q : p)
            pts.push_back(vec3f(q));
        gb.polyline(pts, false, c.color, c.widthPixels, 0.f, true);
        vertexDots(p);
        labelAt = p.back();
        break;
    }
    case MeasurementType::Angle: {
        const Vec3 v = p[1];
        const Vec3 a = p[0] - v, b = p[2] - v;
        gb.element(AnnotationPart::Segment, 0);
        gb.capsule(vec3f(v), vec3f(p[0]), c.color, c.widthPixels);
        gb.element(AnnotationPart::Segment, 1);
        gb.capsule(vec3f(v), vec3f(p[2]), c.color, c.widthPixels);
        gb.element(AnnotationPart::Stroke, 0);
        const double la = length(a), lb = length(b);
        labelAt = v;
        if (la > 0 && lb > 0) {
            const Vec3 ua = a * (1.0 / la), ub = b * (1.0 / lb);
            const double theta = std::acos(std::clamp(dot(ua, ub), -1.0, 1.0));
            const double r = std::min(0.35 * std::min(la, lb), 25.0);
            std::vector<Vec3f> arc;
            if (theta > 1e-4 && theta < kPi - 1e-4) {
                const int n = std::max(8, int(theta / radians(4.0)));
                for (int i = 0; i <= n; ++i) {
                    const double t = double(i) / n;
                    const Vec3 d = ua * (std::sin((1 - t) * theta) / std::sin(theta)) +
                                   ub * (std::sin(t * theta) / std::sin(theta));
                    arc.push_back(vec3f(v + d * r));
                }
                gb.polyline(arc, false, c.color, c.widthPixels);
                labelAt = v + normalized(ua + ub) * (r * 1.45);
            } else {
                labelAt = v + normalized(ua + ub + Vec3{0, 0, 1e-6}) * (r * 1.45);
            }
        }
        vertexDots({p[0], p[1], p[2]});
        labelV = VAlign::Middle;
        labelDy = 0.f;
        break;
    }
    case MeasurementType::Area: {
        std::vector<Vec3f> pts;
        Vec3 centroid;
        for (const Vec3& q : p) {
            pts.push_back(vec3f(q));
            centroid = centroid + q;
        }
        centroid = centroid * (1.0 / double(p.size()));
        const Vec4f fill = withAlpha(c.color, 0.18f * c.color.w);
        for (std::size_t i = 0; i < p.size(); ++i) {
            gb.element(AnnotationPart::Surface, i);
            gb.triangle(vec3f(centroid), pts[i], pts[(i + 1) % p.size()], {0, 0, 0}, fill);
        }
        gb.polyline(pts, true, c.color, c.widthPixels, 0.f, true);
        vertexDots(p);
        labelAt = centroid;
        labelV = VAlign::Middle;
        labelDy = 0.f;
        break;
    }
    }
    gb.element(AnnotationPart::Stroke, 0);
    if (c.showLabel)
        gb.text(vec3f(labelAt), measurementText(c, ctx.world), colors::kWhite, c.labelSizePixels, HAlign::Center,
                labelV, 0.f, labelDy, c.labelBackground, 3.f);
    return finishItem(ctx, gb, kPrioMeasure, c.depth);
}

std::optional<AnnotationItem> crosshair(const Ctx& ctx, const CrosshairViewComponent& c)
{
    GeometryBuilder gb;
    Vec3 lo = c.position - Vec3{c.halfLengthMm, c.halfLengthMm, c.halfLengthMm};
    Vec3 hi = c.position + Vec3{c.halfLengthMm, c.halfLengthMm, c.halfLengthMm};
    if (c.useBounds) {
        lo = c.boundsMin;
        hi = c.boundsMax;
    }
    const Vec4f cols[3] = {c.colorX, c.colorY, c.colorZ};
    const double L[3] = {lo.x, lo.y, lo.z}, H[3] = {hi.x, hi.y, hi.z};
    const double P[3] = {c.position.x, c.position.y, c.position.z};
    auto at = [&](int axis, double v) {
        double q[3] = {P[0], P[1], P[2]};
        q[axis] = v;
        return W(ctx, Vec3{q[0], q[1], q[2]});
    };
    for (int axis = 0; axis < 3; ++axis) {
        if (!(c.axes & (1u << axis)))
            continue;
        if (c.gapMm > 0) {
            gb.capsule(at(axis, L[axis]), at(axis, std::max(L[axis], P[axis] - c.gapMm)), cols[axis], c.widthPixels);
            gb.capsule(at(axis, std::min(H[axis], P[axis] + c.gapMm)), at(axis, H[axis]), cols[axis], c.widthPixels);
        } else {
            gb.capsule(at(axis, L[axis]), at(axis, H[axis]), cols[axis], c.widthPixels);
        }
    }
    if (c.showCenter)
        gb.disc(W(ctx, c.position), {1, 1, 1, 0.9f}, 6.f, 2.f);
    if (c.showPlanes && c.useBounds) {
        // plane normal to axis a at position: rectangle spanning the other two axes
        for (int a = 0; a < 3; ++a) {
            const int u = (a + 1) % 3, v = (a + 2) % 3;
            auto corner = [&](double su, double sv) {
                double q[3] = {P[0], P[1], P[2]};
                q[u] = su ? H[u] : L[u];
                q[v] = sv ? H[v] : L[v];
                return W(ctx, Vec3{q[0], q[1], q[2]});
            };
            const Vec3f c00 = corner(0, 0), c10 = corner(1, 0), c11 = corner(1, 1), c01 = corner(0, 1);
            Vec4f f = cols[a];
            gb.quad(c00, c10, c11, c01, {0, 0, 0}, withAlpha(f, c.planeAlpha));
            gb.polyline({c00, c10, c11, c01}, true, withAlpha(f, 0.8f * f.w), c.widthPixels);
        }
    }
    return finishItem(ctx, gb, kPrioCrosshair, c.depth);
}

} // namespace annotation_extractors

void addAnnotations(EngineBuilder& b)
{
    namespace ex = annotation_extractors;
    b.addExtractor<PointViewComponent, AnnotationItem>(ex::point)
        .addExtractor<LineViewComponent, AnnotationItem>(ex::line)
        .addExtractor<PolylineViewComponent, AnnotationItem>(ex::polyline)
        .addExtractor<PlaneViewComponent, AnnotationItem>(ex::plane)
        .addExtractor<ArrowViewComponent, AnnotationItem>(ex::arrow)
        .addExtractor<TextViewComponent, AnnotationItem>(ex::text)
        .addExtractor<PointCloudViewComponent, AnnotationItem>(ex::pointCloud)
        .addExtractor<ScalarFieldViewComponent, AnnotationItem>(ex::scalarField)
        .addExtractor<ScalarFieldViewComponent, AnnotationItem>(ex::scalarFieldLegend)
        .addExtractor<TransformGizmoComponent, AnnotationItem>(ex::gizmo)
        .addExtractor<OrientationMarkerComponent, AnnotationItem>(ex::orientationMarker)
        .addExtractor<MeasurementViewComponent, AnnotationItem>(ex::measurement)
        .addExtractor<CrosshairViewComponent, AnnotationItem>(ex::crosshair);
    b.addRenderer<AnnotationRenderer>();
}

} // namespace mvx
