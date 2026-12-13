// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <span>
#include <vector>

#include <mvx/annotation/Export.hpp>
#include <mvx/geometry/TriangleMesh.hpp>

namespace mvx {

struct SurfaceDistanceOptions {
    /// Negative where the point lies behind the nearest reference triangle (inside a closed, outward oriented
    /// reference surface); otherwise the distances are >= 0.
    bool signedDistance = false;
};

/// Distance of every vertex of `source` to the surface of `reference` (both in the same space, mm); the
/// result feeds ScalarFieldViewComponent::scalars. Uses a bounding volume hierarchy and all CPU cores.
[[nodiscard]] MVX_ANNOTATION_EXPORT std::vector<float> surfaceDistances(const TriangleMesh& source,
                                                                        const TriangleMesh& reference,
                                                                        const SurfaceDistanceOptions& options = {});
/// The same for arbitrary points (probe samples against a bone model).
[[nodiscard]] MVX_ANNOTATION_EXPORT std::vector<float> surfaceDistances(std::span<const Vec3f> points,
                                                                        const TriangleMesh& reference,
                                                                        const SurfaceDistanceOptions& options = {});

} // namespace mvx
