// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/imaging/VolumeGeometry.hpp>

namespace mvx {

Result<void> VolumeGeometry::validate(std::uint64_t maxVoxels) const
{
    for (int d : dims)
        if (d <= 0)
            return makeError(ErrorCode::InvalidArgument, "volume dimensions must be positive");
    if (voxelCount() > maxVoxels)
        return makeError(ErrorCode::InvalidArgument, "volume has too many voxels");
    if (!(spacing.x > 0 && spacing.y > 0 && spacing.z > 0))
        return makeError(ErrorCode::InvalidArgument, "voxel spacing must be positive");
    constexpr double kTol = 1e-6;
    for (int a = 0; a < 3; ++a) {
        if (std::abs(length(direction[a]) - 1.0) > kTol)
            return makeError(ErrorCode::InvalidArgument, "direction cosines must be unit vectors");
        for (int b = a + 1; b < 3; ++b)
            if (std::abs(dot(direction[a], direction[b])) > kTol)
                return makeError(ErrorCode::InvalidArgument, "direction cosines must be orthogonal");
    }
    if (dot(cross(direction[0], direction[1]), direction[2]) < 0)
        return makeError(ErrorCode::InvalidArgument, "direction cosines must form a right-handed frame");
    return {};
}

Mat4 VolumeGeometry::voxelToPatientMatrix() const noexcept
{
    Mat4 m;
    const double s[3] = {spacing.x, spacing.y, spacing.z};
    for (int c = 0; c < 3; ++c) {
        m.at(0, c) = direction[static_cast<std::size_t>(c)].x * s[c];
        m.at(1, c) = direction[static_cast<std::size_t>(c)].y * s[c];
        m.at(2, c) = direction[static_cast<std::size_t>(c)].z * s[c];
    }
    m.at(0, 3) = origin.x;
    m.at(1, 3) = origin.y;
    m.at(2, 3) = origin.z;
    return m;
}

Mat4 VolumeGeometry::patientToVoxelMatrix() const noexcept
{
    // Orthonormal directions: the inverse is a transpose and a division by spacing.
    Mat4 m;
    const double s[3] = {spacing.x, spacing.y, spacing.z};
    for (int r = 0; r < 3; ++r) {
        const Vec3& d = direction[static_cast<std::size_t>(r)];
        m.at(r, 0) = d.x / s[r];
        m.at(r, 1) = d.y / s[r];
        m.at(r, 2) = d.z / s[r];
        m.at(r, 3) = -(d.x * origin.x + d.y * origin.y + d.z * origin.z) / s[r];
    }
    return m;
}

Vec3 VolumeGeometry::voxelToPatient(const Vec3& ijk) const noexcept
{
    return transformPoint(voxelToPatientMatrix(), ijk);
}

Vec3 VolumeGeometry::patientToVoxel(const Vec3& patient) const noexcept
{
    return transformPoint(patientToVoxelMatrix(), patient);
}

Mat4 VolumeGeometry::patientToTextureMatrix() const noexcept
{
    Mat4 toTex;
    for (int a = 0; a < 3; ++a) {
        toTex.at(a, a) = 1.0 / dims[static_cast<std::size_t>(a)];
        toTex.at(a, 3) = 0.5 / dims[static_cast<std::size_t>(a)];
    }
    return toTex * patientToVoxelMatrix();
}

Vec3 VolumeGeometry::centerPatient() const noexcept
{
    return voxelToPatient({(dims[0] - 1) * 0.5, (dims[1] - 1) * 0.5, (dims[2] - 1) * 0.5});
}

bool VolumeGeometry::containsIndex(const Vec3& p) const noexcept
{
    return p.x >= -0.5 && p.y >= -0.5 && p.z >= -0.5 && p.x <= dims[0] - 0.5 && p.y <= dims[1] - 0.5 &&
           p.z <= dims[2] - 0.5;
}

VolumeGeometry VolumeGeometry::convertedTo(PatientFrame target) const noexcept
{
    VolumeGeometry g = *this;
    g.frame = target;
    g.origin = convert(origin, frame, target);
    for (auto& d : g.direction)
        d = convert(d, frame, target);
    return g;
}

} // namespace mvx
