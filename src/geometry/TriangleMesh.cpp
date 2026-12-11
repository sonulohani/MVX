// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/geometry/TriangleMesh.hpp>

#include <cmath>
#include <numbers>

namespace mvx {

Result<void> TriangleMesh::validate() const
{
    if (indices.size() % 3 != 0)
        return makeError(ErrorCode::InvalidArgument, "index count is not a multiple of 3");
    if (!normals.empty() && normals.size() != positions.size())
        return makeError(ErrorCode::InvalidArgument, "normals must be empty or match the position count");
    for (const auto& p : positions)
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
            return makeError(ErrorCode::InvalidArgument, "non-finite vertex position");
    for (auto i : indices)
        if (i >= positions.size())
            return makeError(ErrorCode::InvalidArgument, "index out of range");
    return {};
}

Aabb TriangleMesh::bounds() const
{
    Aabb b;
    for (const auto& p : positions)
        b.expand({p.x, p.y, p.z});
    return b;
}

BoundingSphere TriangleMesh::boundingSphere() const
{
    const Aabb b = bounds();
    if (b.isEmpty())
        return {};
    BoundingSphere s{b.center(), 0};
    for (const auto& p : positions)
        s.radius = std::max(s.radius, length(Vec3{p.x, p.y, p.z} - s.center));
    return s;
}

void TriangleMesh::computeNormals()
{
    std::vector<Vec3> acc(positions.size());
    for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
        const auto a = positions[indices[t]], b = positions[indices[t + 1]], c = positions[indices[t + 2]];
        const Vec3 pa{a.x, a.y, a.z}, pb{b.x, b.y, b.z}, pc{c.x, c.y, c.z};
        const Vec3 n = cross(pb - pa, pc - pa); // length = 2 * area -> area weighting
        for (int k = 0; k < 3; ++k) {
            auto& v = acc[indices[t + static_cast<std::size_t>(k)]];
            v = v + n;
        }
    }
    normals.resize(positions.size());
    for (std::size_t i = 0; i < acc.size(); ++i)
        normals[i] = toFloat(normalized(acc[i]));
}

namespace primitives {

TriangleMesh makeBox(const Vec3& size)
{
    TriangleMesh m;
    const float hx = static_cast<float>(size.x * 0.5), hy = static_cast<float>(size.y * 0.5),
                hz = static_cast<float>(size.z * 0.5);
    struct Face { Vec3f n, u, v; };
    const Face faces[6] = {
        {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},   {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
        {{0, 1, 0}, {0, 0, 1}, {1, 0, 0}},   {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
        {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},   {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}},
    };
    for (const auto& f : faces) {
        const auto base = static_cast<std::uint32_t>(m.positions.size());
        const float sx[4] = {-1, 1, 1, -1}, sy[4] = {-1, -1, 1, 1};
        for (int i = 0; i < 4; ++i) {
            const float px = (f.n.x + f.u.x * sx[i] + f.v.x * sy[i]) * hx;
            const float py = (f.n.y + f.u.y * sx[i] + f.v.y * sy[i]) * hy;
            const float pz = (f.n.z + f.u.z * sx[i] + f.v.z * sy[i]) * hz;
            m.positions.push_back({px, py, pz});
            m.normals.push_back(f.n);
        }
        // u x v == n for every face above, so (0,1,2) is counter-clockwise seen from outside.
        for (auto k : {0u, 1u, 2u, 0u, 2u, 3u})
            m.indices.push_back(base + k);
    }
    return m;
}

TriangleMesh makeSphere(double radius, int segments, int rings)
{
    TriangleMesh m;
    segments = std::max(segments, 3);
    rings = std::max(rings, 2);
    for (int r = 0; r <= rings; ++r) {
        const double phi = std::numbers::pi * r / rings; // 0 at +Z pole
        // exact values at the poles and the seam, so coincident vertices are bit-identical (welding, CSG)
        const double sinPhi = (r == 0 || r == rings) ? 0.0 : std::sin(phi);
        const double cosPhi = r == 0 ? 1.0 : r == rings ? -1.0 : std::cos(phi);
        for (int s = 0; s <= segments; ++s) {
            const double theta = 2.0 * std::numbers::pi * (s == segments ? 0 : s) / segments;
            const Vec3 n{sinPhi * std::cos(theta), sinPhi * std::sin(theta), cosPhi};
            m.positions.push_back(toFloat(n * radius));
            m.normals.push_back(toFloat(n));
        }
    }
    const auto stride = static_cast<std::uint32_t>(segments + 1);
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < segments; ++s) {
            const auto a = static_cast<std::uint32_t>(r) * stride + static_cast<std::uint32_t>(s);
            const auto b = a + stride;
            for (auto i : {a, b, a + 1, a + 1, b, b + 1})
                m.indices.push_back(i);
        }
    // Drop degenerate triangles at the poles' collapsed edges is unnecessary for rendering.
    return m;
}

TriangleMesh makeCylinder(double radius, double height, int segments)
{
    TriangleMesh m;
    segments = std::max(segments, 3);
    for (int s = 0; s <= segments; ++s) {
        const double theta = 2.0 * std::numbers::pi * (s == segments ? 0 : s) / segments; // exact seam
        const Vec3 n{std::cos(theta), std::sin(theta), 0};
        m.positions.push_back(toFloat(Vec3{n.x * radius, n.y * radius, 0}));
        m.normals.push_back(toFloat(n));
        m.positions.push_back(toFloat(Vec3{n.x * radius, n.y * radius, height}));
        m.normals.push_back(toFloat(n));
    }
    for (int s = 0; s < segments; ++s) {
        const auto a = static_cast<std::uint32_t>(s * 2);
        for (auto i : {a, a + 2, a + 1, a + 1, a + 2, a + 3})
            m.indices.push_back(i);
    }
    for (int cap = 0; cap < 2; ++cap) {
        const double z = cap ? height : 0.0;
        const Vec3f n{0, 0, cap ? 1.f : -1.f};
        const auto center = static_cast<std::uint32_t>(m.positions.size());
        m.positions.push_back({0, 0, static_cast<float>(z)});
        m.normals.push_back(n);
        for (int s = 0; s <= segments; ++s) {
            const double theta = 2.0 * std::numbers::pi * (s == segments ? 0 : s) / segments;
            m.positions.push_back(toFloat(Vec3{std::cos(theta) * radius, std::sin(theta) * radius, z}));
            m.normals.push_back(n);
        }
        for (int s = 0; s < segments; ++s) {
            const auto a = center + 1 + static_cast<std::uint32_t>(s);
            if (cap)
                for (auto i : {center, a, a + 1})
                    m.indices.push_back(i);
            else
                for (auto i : {center, a + 1, a})
                    m.indices.push_back(i);
        }
    }
    return m;
}

} // namespace primitives
} // namespace mvx
