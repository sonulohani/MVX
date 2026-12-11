// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>

#include <mvx/core/Handle.hpp>
#include <mvx/core/Math.hpp>
#include <mvx/imaging/VolumeGeometry.hpp>
#include <mvx/imaging/WindowLevel.hpp>
#include <mvx/scene/Entity.hpp>
#include <mvx/volume/TransferFunction.hpp>

namespace mvx {

enum class VolumeRenderMode {
    Dvr,    ///< direct volume rendering: front-to-back compositing through the transfer function
    Mip,    ///< maximum intensity projection
    Slice,  ///< a single plane through the volume (MPR); see SlicePlane
};

/// A plane in patient space (mm): the points p with dot(normal, p - point) == 0.
struct SlicePlane {
    Vec3 point;
    Vec3 normal{0, 0, 1};

    /// The plane through the volume at `fraction` (0..1) along voxel axis `axis`
    /// (0 = i, 1 = j, 2 = k), perpendicular to that axis. For an axial CT this is
    /// the usual axial/coronal/sagittal slice stack.
    [[nodiscard]] static SlicePlane alongVoxelAxis(const VolumeGeometry& g, int axis, double fraction)
    {
        Vec3 idx{(g.dims[0] - 1) * 0.5, (g.dims[1] - 1) * 0.5, (g.dims[2] - 1) * 0.5};
        const double n = static_cast<double>(g.dims[static_cast<std::size_t>(axis)] - 1);
        (axis == 0 ? idx.x : axis == 1 ? idx.y : idx.z) = fraction * n;
        return {g.voxelToPatient(idx), g.direction[static_cast<std::size_t>(axis)]};
    }
};

/// Application component: draw an ImageVolume. The entity's world transform maps
/// patient space (mm) to world space, so a volume is placed and registered like
/// any other entity. Needs `volumeExtractor()` and a `VolumeRenderer`.
struct VolumeComponent {
    VolumeHandle volume;
    VolumeRenderMode mode = VolumeRenderMode::Dvr;
    WindowLevel window = WindowLevel::softTissue();
    TransferFunction transferFunction = TransferFunction::grayscale();
    float opacityScale = 1.0f;       ///< multiplies the transfer function opacity
    double sampleDistanceMm = 0.0;   ///< ray step; 0 = half the smallest voxel spacing
    bool shaded = false;             ///< gradient lighting (DVR)
    SlicePlane slice;                ///< used by VolumeRenderMode::Slice
};

} // namespace mvx
