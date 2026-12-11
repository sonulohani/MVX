// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <vector>

#include <mvx/core/Math.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/geometry/Export.hpp>

namespace mvx {

struct Aabb {
    Vec3 min{1e300, 1e300, 1e300};
    Vec3 max{-1e300, -1e300, -1e300};
    [[nodiscard]] bool isEmpty() const noexcept { return min.x > max.x; }
    void expand(const Vec3& p) noexcept
    {
        min = {std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z)};
        max = {std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z)};
    }
    [[nodiscard]] Vec3 center() const noexcept { return (min + max) * 0.5; }
};

struct BoundingSphere {
    Vec3 center;
    double radius = 0;
};

/// CPU-side indexed triangle mesh (millimetres). Holds no GPU resources.
/// Share it as std::shared_ptr<const TriangleMesh>; never mutate after
/// handing it to a MeshLibrary (publish a new revision instead).
struct TriangleMesh {
    std::vector<Vec3f> positions;
    std::vector<Vec3f> normals;       ///< empty or one per position
    std::vector<std::uint32_t> indices; ///< multiple of 3

    [[nodiscard]] std::size_t triangleCount() const noexcept { return indices.size() / 3; }
    [[nodiscard]] std::size_t byteSize() const noexcept
    {
        return positions.size() * sizeof(Vec3f) + normals.size() * sizeof(Vec3f) + indices.size() * sizeof(std::uint32_t);
    }

    /// Index range, normal count and finite-ness checks.
    [[nodiscard]] MVX_GEOMETRY_EXPORT Result<void> validate() const;
    [[nodiscard]] MVX_GEOMETRY_EXPORT Aabb bounds() const;
    [[nodiscard]] MVX_GEOMETRY_EXPORT BoundingSphere boundingSphere() const;
    /// Area-weighted smooth vertex normals (replaces `normals`).
    MVX_GEOMETRY_EXPORT void computeNormals();
};

namespace primitives {
/// Axis-aligned box centred at the origin with flat-shaded faces.
[[nodiscard]] MVX_GEOMETRY_EXPORT TriangleMesh makeBox(const Vec3& size);
/// UV sphere centred at the origin with smooth normals.
[[nodiscard]] MVX_GEOMETRY_EXPORT TriangleMesh makeSphere(double radius, int segments = 24, int rings = 12);
/// Cylinder along +Z from z = 0 to z = height (open ends omitted: caps included).
[[nodiscard]] MVX_GEOMETRY_EXPORT TriangleMesh makeCylinder(double radius, double height, int segments = 24);
} // namespace primitives

} // namespace mvx
