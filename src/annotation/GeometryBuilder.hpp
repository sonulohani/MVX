// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Internal: assembles AnnotationGeometry from points, strokes, text and simple solids.

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include <mvx/annotation/Annotation.hpp>

#include "Font.hpp"

namespace mvx::annotation {

[[nodiscard]] inline std::uint8_t unorm8(float v)
{
    return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.f, 1.f) * 255.f));
}

[[nodiscard]] inline Vec3f vec3f(const Vec3& v)
{
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}
[[nodiscard]] inline Vec3 vec3d(const Vec3f& v) { return {v.x, v.y, v.z}; }

[[nodiscard]] inline Vec4f withAlpha(Vec4f c, float a)
{
    c.w = a;
    return c;
}
[[nodiscard]] inline Vec4f scaled(Vec4f c, float k)
{
    return {std::min(c.x * k, 1.f), std::min(c.y * k, 1.f), std::min(c.z * k, 1.f), c.w};
}

class GeometryBuilder {
public:
    GeometryBuilder() : m_geo(makeGeometry()) {}

    /// Round-capped segment of `widthPixels` (zero length gives a disc).
    void capsule(const Vec3f& a, const Vec3f& b, const Vec4f& color, float widthPixels, float outlinePixels = 0.f,
                 float dashPixels = 0.f, float o0x = 0, float o0y = 0, float o1x = 0, float o1y = 0)
    {
        if (color.w <= 0.f || widthPixels <= 0.f)
            return;
        AnnotationCapsule c{};
        c.p0[0] = a.x; c.p0[1] = a.y; c.p0[2] = a.z;
        c.p1[0] = b.x; c.p1[1] = b.y; c.p1[2] = b.z;
        c.widthPixels = widthPixels;
        c.outlinePixels = outlinePixels;
        c.o0[0] = o0x; c.o0[1] = o0y; c.o1[0] = o1x; c.o1[1] = o1y;
        c.rgba[0] = unorm8(color.x); c.rgba[1] = unorm8(color.y); c.rgba[2] = unorm8(color.z); c.rgba[3] = unorm8(color.w);
        c.dashPixels = dashPixels;
        m_geo->capsules.push_back(c);
    }
    void disc(const Vec3f& p, const Vec4f& color, float diameterPixels, float outlinePixels = 0.f)
    {
        capsule(p, p, color, diameterPixels, outlinePixels);
    }
    /// Labels what is appended from now on for picking.
    void element(AnnotationPart part, std::size_t id)
    {
        const std::size_t triangles = (m_geo->indices.empty() ? m_geo->vertices.size() : m_geo->indices.size()) / 3;
        m_geo->elements.push_back({static_cast<std::uint32_t>(m_geo->capsules.size()),
                                   static_cast<std::uint32_t>(triangles), part, static_cast<std::uint32_t>(id)});
    }
    /// A polyline of capsules; `segments` labels each as AnnotationPart::Segment.
    void polyline(const std::vector<Vec3f>& pts, bool closed, const Vec4f& color, float widthPixels, float dash = 0.f,
                  bool segments = false)
    {
        for (std::size_t i = 1; i < pts.size(); ++i) {
            if (segments)
                element(AnnotationPart::Segment, i - 1);
            capsule(pts[i - 1], pts[i], color, widthPixels, 0.f, dash);
        }
        if (closed && pts.size() > 2) {
            if (segments)
                element(AnnotationPart::Segment, pts.size() - 1);
            capsule(pts.back(), pts.front(), color, widthPixels, 0.f, dash);
        }
    }

    std::uint32_t vertex(const Vec3f& p, const Vec3f& n, const Vec4f& color)
    {
        AnnotationVertex v{};
        v.position[0] = p.x; v.position[1] = p.y; v.position[2] = p.z;
        v.normal[0] = n.x; v.normal[1] = n.y; v.normal[2] = n.z;
        v.rgba[0] = unorm8(color.x); v.rgba[1] = unorm8(color.y); v.rgba[2] = unorm8(color.z); v.rgba[3] = unorm8(color.w);
        m_geo->vertices.push_back(v);
        return static_cast<std::uint32_t>(m_geo->vertices.size() - 1);
    }
    /// Appends one triangle to the (unindexed) list; use only on geometries built without indices.
    void triangle(const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& n, const Vec4f& color)
    {
        vertex(a, n, color);
        vertex(b, n, color);
        vertex(c, n, color);
    }
    void quad(const Vec3f& a, const Vec3f& b, const Vec3f& c, const Vec3f& d, const Vec3f& n, const Vec4f& color)
    {
        triangle(a, b, c, n, color);
        triangle(a, c, d, n, color);
    }

    /// Cone from the base centre to the tip (lit, smooth side normals, flat base).
    void cone(const Vec3& base, const Vec3& tip, double radius, const Vec4f& color, int segments = 20)
    {
        const Vec3 axis = tip - base;
        const double h = length(axis);
        if (h <= 0 || radius <= 0)
            return;
        const Vec3 u = axis * (1.0 / h);
        Vec3 t = std::abs(u.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
        const Vec3 e1 = normalized(cross(u, t));
        const Vec3 e2 = cross(u, e1);
        auto rim = [&](int i) {
            const double a = 2.0 * kPi * i / segments;
            return std::pair<Vec3, Vec3>{base + (e1 * std::cos(a) + e2 * std::sin(a)) * radius,
                                         e1 * std::cos(a) + e2 * std::sin(a)};
        };
        const Vec3f nBase = vec3f(-u);
        for (int i = 0; i < segments; ++i) {
            const auto [p0, r0] = rim(i);
            const auto [p1, r1] = rim(i + 1);
            const Vec3 rm = normalized(r0 + r1);
            const Vec3f ns = vec3f(normalized(rm * h + u * radius));
            const Vec3f n0 = vec3f(normalized(r0 * h + u * radius)), n1 = vec3f(normalized(r1 * h + u * radius));
            vertex(vec3f(p0), n0, color);
            vertex(vec3f(p1), n1, color);
            vertex(vec3f(tip), ns, color);
            // base cap
            vertex(vec3f(base), nBase, color);
            vertex(vec3f(p1), nBase, color);
            vertex(vec3f(p0), nBase, color);
        }
    }

    /// Axis-aligned (in the given frame) box: centre, three orthogonal half-extent vectors.
    void box(const Vec3& c, const Vec3& hx, const Vec3& hy, const Vec3& hz, const Vec4f& color)
    {
        const Vec3 ax[3] = {hx, hy, hz};
        for (int i = 0; i < 3; ++i) {
            const Vec3 u = ax[(i + 1) % 3], v = ax[(i + 2) % 3];
            for (int sgn = -1; sgn <= 1; sgn += 2) {
                const Vec3 f = c + ax[i] * double(sgn);
                const Vec3f n = vec3f(normalized(ax[i] * double(sgn)));
                const Vec3f a = vec3f(f - u - v), b = vec3f(f + u - v), cc = vec3f(f + u + v), d = vec3f(f - u + v);
                if (sgn > 0)
                    quad(a, b, cc, d, n, color);
                else
                    quad(a, d, cc, b, n, color);
            }
        }
    }

    /// Text made of capsule strokes around the anchor. Layout is in pixels relative to the anchor.
    void text(const Vec3f& anchor, const std::string& str, const Vec4f& color, float sizePixels, HAlign ha, VAlign va,
              float offsetX, float offsetY, const Vec4f& background, float padding)
    {
        const auto cps = decodeUtf8(str);
        if (cps.empty() || sizePixels <= 0.f)
            return;
        const float s = sizePixels / kGlyphHeight;
        const TextExtent ext = textExtent(cps);
        const float w = ext.width * s, h = ext.height * s;
        float x0 = offsetX, y0 = offsetY;
        x0 += ha == HAlign::Left ? 0.f : (ha == HAlign::Center ? -w * 0.5f : -w);
        y0 += va == VAlign::Top ? 0.f : (va == VAlign::Middle ? -h * 0.5f : -h);
        if (background.w > 0.f) {
            const float plateH = h + 2.f * padding;
            const float r = plateH * 0.5f;
            float xa = x0 - padding + r, xb = x0 + w + padding - r;
            if (xa > xb)
                xa = xb = (xa + xb) * 0.5f;
            const float cy = y0 + h * 0.5f;
            capsule(anchor, anchor, background, plateH, 0.f, 0.f, xa, cy, xb, cy);
        }
        const float stroke = std::max(1.0f, s * 0.92f);
        forEachStroke(cps, [&](std::size_t, float lineWidth, float gx0, float gx1, float gy) {
            const float lineShift = ha == HAlign::Left ? 0.f : (ha == HAlign::Center ? (ext.width - lineWidth) * 0.5f * s
                                                                                      : (ext.width - lineWidth) * s);
            capsule(anchor, anchor, color, stroke, 0.f, 0.f, x0 + lineShift + gx0 * s, y0 + gy * s,
                    x0 + lineShift + gx1 * s, y0 + gy * s);
        });
    }

    [[nodiscard]] AnnotationGeometry& geometry() { return *m_geo; }
    [[nodiscard]] bool empty() const { return m_geo->empty(); }
    [[nodiscard]] std::shared_ptr<const AnnotationGeometry> finish() { return std::move(m_geo); }

private:
    std::shared_ptr<AnnotationGeometry> m_geo;
};

} // namespace mvx::annotation
