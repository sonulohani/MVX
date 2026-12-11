// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <array>
#include <cstdint>

#include <mvx/core/Math.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/imaging/CoordinateSystem.hpp>
#include <mvx/imaging/Export.hpp>

namespace mvx {

/// Placement of a voxel grid in patient space.
///
/// `patient = origin + [d0 d1 d2] * diag(spacing) * ijk`, where d0..d2 are the
/// direction cosines of the i, j and k axes. Voxel (i,j,k) is *centred* at integer
/// indices; the volume box spans index -0.5 .. dims-0.5 on each axis.
struct MVX_IMAGING_EXPORT VolumeGeometry {
    std::array<int, 3> dims{1, 1, 1};
    Vec3 origin;                       ///< mm, patient position of voxel (0,0,0)'s centre
    Vec3 spacing{1, 1, 1};             ///< mm between voxel centres along i, j, k
    std::array<Vec3, 3> direction{Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}};
    PatientFrame frame = PatientFrame::LPS;

    /// Positive dims and spacing, orthonormal and right-handed direction cosines.
    /// `maxVoxels` bounds the grid for volumes held in memory; streamed volumes pass a larger limit.
    [[nodiscard]] Result<void> validate(std::uint64_t maxVoxels = (1ull << 32)) const;

    [[nodiscard]] std::uint64_t voxelCount() const noexcept
    {
        return static_cast<std::uint64_t>(dims[0]) * static_cast<std::uint64_t>(dims[1]) *
               static_cast<std::uint64_t>(dims[2]);
    }

    /// Continuous voxel index -> patient mm.
    [[nodiscard]] Vec3 voxelToPatient(const Vec3& ijk) const noexcept;
    /// Patient mm -> continuous voxel index (valid for a validated geometry).
    [[nodiscard]] Vec3 patientToVoxel(const Vec3& patient) const noexcept;
    [[nodiscard]] Mat4 voxelToPatientMatrix() const noexcept;
    [[nodiscard]] Mat4 patientToVoxelMatrix() const noexcept;
    /// Patient mm -> normalised texture coordinates ((i + 0.5) / dims): 0..1 inside the box.
    [[nodiscard]] Mat4 patientToTextureMatrix() const noexcept;
    /// Voxel box size in mm.
    [[nodiscard]] Vec3 extentMm() const noexcept
    {
        return {dims[0] * spacing.x, dims[1] * spacing.y, dims[2] * spacing.z};
    }
    /// Centre of the volume box in patient mm.
    [[nodiscard]] Vec3 centerPatient() const noexcept;
    /// True when the continuous index lies inside the box (-0.5 .. dims-0.5).
    [[nodiscard]] bool containsIndex(const Vec3& ijk) const noexcept;

    /// The same grid expressed in another patient frame.
    [[nodiscard]] VolumeGeometry convertedTo(PatientFrame target) const noexcept;
};

} // namespace mvx
