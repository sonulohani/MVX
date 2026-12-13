// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <limits>
#include <optional>

#include <mvx/core/Math.hpp>
#include <mvx/geometry/MeshProvider.hpp>
#include <mvx/rendering/Export.hpp>
#include <mvx/rendering/PickTypes.hpp>
#include <mvx/rendering/SceneRenderData.hpp>

namespace mvx {

/// A pick hit expressed in the picked entity's mesh space (CPU only, no GPU work).
struct PickSurfaceCoordinates {
    Vec3 localPosition;                 ///< the hit's world point in the entity's mesh (local) space
    bool hasMesh = false;               ///< false when only the transform was available (no mesh data)
    std::uint32_t triangle = std::numeric_limits<std::uint32_t>::max();  ///< nearest triangle of the mesh
    Vec3 barycentric;                   ///< weights of the triangle's three vertices (index order) at the point nearest to the hit
    double triangleDistance = 0.0;      ///< local-space distance from the hit to that triangle (0 on the mesh surface;
                                        ///< > 0 for a CSG cut face, which is not part of the base mesh)
    std::uint32_t nearestVertex = std::numeric_limits<std::uint32_t>::max(); ///< vertex index of that triangle closest to the hit
    Vec3 nearestVertexPosition;         ///< its local position
    Vec3 triangleNormal;                ///< world-space unit normal of the triangle (flat, from the winding)
};

/// Converts a world point to the local space of a mesh instance placed with `world` and, when `mesh` is given,
/// finds the nearest triangle (brute force, O(triangles)), the barycentric coordinates and the nearest vertex.
/// nullopt when `world` is singular.
[[nodiscard]] MVX_RENDERING_EXPORT std::optional<PickSurfaceCoordinates>
surfaceCoordinates(const Mat4& world, const TriangleMesh* mesh, const Vec3& worldPoint);

/// Same for a pick hit on an ordinary mesh: the entity's world transform and mesh handle come from `snapshot.meshes`
/// and the mesh data from `meshes` (may be null, for example when the application streams its own data: then only
/// `localPosition` is filled). nullopt when the entity is not an ordinary mesh of the snapshot. For CSG hits use
/// csgSurfaceCoordinates() (Csg module), which also covers CSG bases.
[[nodiscard]] MVX_RENDERING_EXPORT std::optional<PickSurfaceCoordinates>
pickSurfaceCoordinates(const PickHit& hit, const SceneRenderData& snapshot, const IMeshProvider* meshes);

} // namespace mvx
