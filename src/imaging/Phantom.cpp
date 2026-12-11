// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/imaging/Phantom.hpp>

namespace mvx {

namespace {
VolumeGeometry centred(std::array<int, 3> dims, Vec3 spacing)
{
    VolumeGeometry g;
    g.dims = dims;
    g.spacing = spacing;
    g.origin = {-(dims[0] - 1) * 0.5 * spacing.x, -(dims[1] - 1) * 0.5 * spacing.y, -(dims[2] - 1) * 0.5 * spacing.z};
    return g;
}
} // namespace

Result<std::shared_ptr<const ImageVolume>> makeSpherePhantom(std::array<int, 3> dims, Vec3 spacing, double radius,
                                                             std::int16_t inside, std::int16_t outside)
{
    const VolumeGeometry g = centred(dims, spacing);
    if (auto v = g.validate(); !v)
        return v.error();
    std::vector<std::int16_t> voxels(static_cast<std::size_t>(g.voxelCount()), outside);
    std::size_t n = 0;
    for (int k = 0; k < dims[2]; ++k)
        for (int j = 0; j < dims[1]; ++j)
            for (int i = 0; i < dims[0]; ++i, ++n) {
                const Vec3 p = g.voxelToPatient({double(i), double(j), double(k)});
                if (length(p) <= radius)
                    voxels[n] = inside;
            }
    return ImageVolume::create(g, std::move(voxels));
}

Result<std::shared_ptr<const ImageVolume>> makeCtPhantom(int size, double spacing)
{
    const VolumeGeometry g = centred({size, size, size}, {spacing, spacing, spacing});
    if (auto v = g.validate(); !v)
        return v.error();
    const double half = size * spacing * 0.5; // box half extent
    std::vector<std::int16_t> voxels(static_cast<std::size_t>(g.voxelCount()), -1000);
    std::size_t n = 0;
    for (int k = 0; k < size; ++k)
        for (int j = 0; j < size; ++j)
            for (int i = 0; i < size; ++i, ++n) {
                const Vec3 p = g.voxelToPatient({double(i), double(j), double(k)});
                const double bx = p.x / (0.85 * half), by = p.y / (0.65 * half), bz = p.z / (0.75 * half);
                if (bx * bx + by * by + bz * bz > 1.0)
                    continue; // air
                std::int16_t hu = 40; // soft tissue
                if (length(p - Vec3{0.3 * half, 0, 0}) < 0.25 * half)
                    hu = 1000; // bone
                else if (length(p - Vec3{-0.3 * half, 0, 0}) < 0.25 * half)
                    hu = -700; // lung-like cavity
                voxels[n] = hu;
            }
    return ImageVolume::create(g, std::move(voxels));
}

} // namespace mvx
