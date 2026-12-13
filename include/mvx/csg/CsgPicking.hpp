// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <optional>

#include <mvx/csg/Export.hpp>
#include <mvx/rendering/PickCoordinates.hpp>

namespace mvx {

/// pickSurfaceCoordinates() that also resolves CSG operands: for a hit on a CSG base (the entity picking reports for
/// CSG results) the coordinates are in the base's mesh space and the nearest triangle is the base mesh's; a cut face
/// is not part of the base mesh, so `triangleDistance` tells how far the hit is from it. Falls back to the ordinary
/// meshes of the snapshot. `meshes` may be null (then only `localPosition` is filled).
[[nodiscard]] MVX_CSG_EXPORT std::optional<PickSurfaceCoordinates>
csgSurfaceCoordinates(const PickHit& hit, const SceneRenderData& snapshot, const IMeshProvider* meshes);

} // namespace mvx
