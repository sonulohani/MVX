// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>

#include <mvx/core/Math.hpp>
#include <mvx/scene/Entity.hpp>

namespace mvx {

/// What kind of surface a pick landed on.
enum class PickSurface : std::uint8_t {
    Mesh = 0,           ///< an ordinary mesh (MeshPicker)
    CsgBase,            ///< the untouched surface of a CSG base (`tool` is the paint tool when the surface is painted)
    CsgCutFace,         ///< a face created by a subtract tool inside a CSG base (`tool` is that tool)
    CsgPaintInterior    ///< the translucent interior of a paint tool inside a CSG base (`tool` is that tool)
};

/// What a pick found.
///
/// Ordinary meshes: `entity` is the mesh entity, `position` its surface point, `surface == Mesh`.
/// CSG results (docs/gpu_csg.md, "Picking"): `entity` is always the CSG **base** entity, `position` and `normal`
/// describe the visible result surface (a cut face reports a point on the cut face, not on the base surface
/// behind it) and `tool` names the tool entity that created or painted the surface.
struct PickHit {
    Entity entity;
    Vec3 position;                 ///< world space, taken from the rasterized fragment at the pixel centre
    PickSurface surface = PickSurface::Mesh;
    Entity tool{};                  ///< null unless `surface` involves a CSG tool (see PickSurface)
    Vec3 normal{};                 ///< world-space unit outward normal of the result solid; valid when `hasNormal`
    bool hasNormal = false;        ///< true for CSG hits; ordinary mesh hits leave it false (see pickSurfaceCoordinates)
};

} // namespace mvx
