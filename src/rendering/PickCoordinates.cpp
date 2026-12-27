// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/PickCoordinates.hpp>

#include <cmath>

namespace mvx {

namespace {

Vec3 toVec3(const Vec3f& v) { return {v.x, v.y, v.z}; }

struct Closest {
    Vec3 point;
    Vec3 bary;
};

/// Closest point on triangle abc to p (Ericson, Real-Time Collision Detection 5.1.5), with barycentrics.
Closest closestOnTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c)
{
    const Vec3 ab = b - a, ac = c - a, ap = p - a;
    const double d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0)
        return {a, {1, 0, 0}};
    const Vec3 bp = p - b;
    const double d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3)
        return {b, {0, 1, 0}};
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        const double v = d1 / (d1 - d3);
        return {a + ab * v, {1 - v, v, 0}};
    }
    const Vec3 cp = p - c;
    const double d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6)
        return {c, {0, 0, 1}};
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        const double w = d2 / (d2 - d6);
        return {a + ac * w, {1 - w, 0, w}};
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return {b + (c - b) * w, {0, 1 - w, w}};
    }
    const double denom = 1.0 / (va + vb + vc);
    const double v = vb * denom, w = vc * denom;
    return {a + ab * v + ac * w, {1 - v - w, v, w}};
}

} // namespace

namespace {

/// surfaceCoordinates() over the triangles [first, last).
std::optional<PickSurfaceCoordinates> coordinates(const Mat4& world, const TriangleMesh* mesh, const Vec3& worldPoint,
                                                  std::size_t first, std::size_t last)
{
    const auto inv = inverse(world);
    if (!inv)
        return std::nullopt;
    PickSurfaceCoordinates out;
    out.localPosition = transformPoint(*inv, worldPoint);
    if (!mesh || mesh->indices.size() < 3)
        return out;

    double best = std::numeric_limits<double>::infinity();
    std::size_t bestTri = 0;
    Closest bestClosest{};
    for (std::size_t t = first; t < std::min(last, mesh->triangleCount()); ++t) {
        const std::uint32_t i0 = mesh->indices[3 * t], i1 = mesh->indices[3 * t + 1], i2 = mesh->indices[3 * t + 2];
        if (i0 >= mesh->positions.size() || i1 >= mesh->positions.size() || i2 >= mesh->positions.size())
            continue;
        const Closest c = closestOnTriangle(out.localPosition, toVec3(mesh->positions[i0]), toVec3(mesh->positions[i1]),
                                            toVec3(mesh->positions[i2]));
        const Vec3 d = out.localPosition - c.point;
        const double dist2 = dot(d, d);
        if (dist2 < best) {
            best = dist2;
            bestTri = t;
            bestClosest = c;
        }
    }
    if (!std::isfinite(best))
        return out;

    out.hasMesh = true;
    out.triangle = static_cast<std::uint32_t>(bestTri);
    out.barycentric = bestClosest.bary;
    out.triangleDistance = std::sqrt(best);
    const std::uint32_t idx[3] = {mesh->indices[3 * bestTri], mesh->indices[3 * bestTri + 1], mesh->indices[3 * bestTri + 2]};
    double nearest = std::numeric_limits<double>::infinity();
    for (std::uint32_t i : idx) {
        const Vec3 p = toVec3(mesh->positions[i]);
        const Vec3 d = out.localPosition - p;
        if (const double dd = dot(d, d); dd < nearest) {
            nearest = dd;
            out.nearestVertex = i;
            out.nearestVertexPosition = p;
        }
    }
    const Vec3 a = toVec3(mesh->positions[idx[0]]), b = toVec3(mesh->positions[idx[1]]), c = toVec3(mesh->positions[idx[2]]);
    // Normals transform with the inverse transpose: n_world = (M^-1)^T n_local.
    const Vec3 nl = cross(b - a, c - a);
    const Mat4& m = *inv;
    const Vec3 nw{m.at(0, 0) * nl.x + m.at(1, 0) * nl.y + m.at(2, 0) * nl.z,
                  m.at(0, 1) * nl.x + m.at(1, 1) * nl.y + m.at(2, 1) * nl.z,
                  m.at(0, 2) * nl.x + m.at(1, 2) * nl.y + m.at(2, 2) * nl.z};
    out.triangleNormal = normalized(nw);
    return out;
}

} // namespace

std::optional<PickSurfaceCoordinates> surfaceCoordinates(const Mat4& world, const TriangleMesh* mesh, const Vec3& worldPoint)
{
    return coordinates(world, mesh, worldPoint, 0, std::numeric_limits<std::size_t>::max());
}

std::optional<PickSurfaceCoordinates> pickSurfaceCoordinates(const PickHit& hit, const SceneRenderData& snapshot,
                                                             const IMeshProvider* meshes)
{
    for (const MeshItem& m : snapshot.meshes) {
        if (m.entity != hit.entity)
            continue;
        const std::shared_ptr<const TriangleMesh> data = meshes ? meshes->mesh(m.mesh) : nullptr;
        // A GPU mesh hit names its triangle: no search over the mesh.
        if (const auto* d = hit.as<MeshPickDetail>(); d && d->mesh == m.mesh && data && d->primitive < data->triangleCount())
            return coordinates(m.worldDouble, data.get(), hit.position, d->primitive, d->primitive + 1);
        return surfaceCoordinates(m.worldDouble, data.get(), hit.position);
    }
    return std::nullopt;
}

} // namespace mvx
