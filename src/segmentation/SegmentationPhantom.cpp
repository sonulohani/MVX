// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/segmentation/SegmentationPhantom.hpp>

#include <cmath>

namespace mvx {

namespace {

struct Ellipsoid {
    Vec3 centre, radii; ///< fractions of the box's half extent
    [[nodiscard]] bool contains(const Vec3& p) const
    {
        const double x = (p.x - centre.x) / radii.x, y = (p.y - centre.y) / radii.y, z = (p.z - centre.z) / radii.z;
        return x * x + y * y + z * z <= 1.0;
    }
};

struct Structure {
    std::uint32_t id;
    Ellipsoid shape;
    std::int16_t hu;
    const char* name;
    Vec3f color;
};

// LPS: +x left, +y posterior, +z superior. Later entries are painted over earlier ones.
const Structure kStructures[] = {
    {phantomLabels::Liver, {{-0.34, -0.10, 0.10}, {0.34, 0.36, 0.40}}, 60, "Liver", {0.80f, 0.35f, 0.25f}},
    {phantomLabels::Spleen, {{0.45, 0.05, 0.18}, {0.18, 0.20, 0.24}}, 50, "Spleen", {0.60f, 0.25f, 0.65f}},
    {phantomLabels::LeftKidney, {{0.30, 0.22, -0.28}, {0.13, 0.13, 0.22}}, 30, "Left kidney", {0.95f, 0.70f, 0.20f}},
    {phantomLabels::RightKidney, {{-0.30, 0.22, -0.32}, {0.13, 0.13, 0.22}}, 30, "Right kidney", {0.20f, 0.70f, 0.35f}},
    {phantomLabels::Vertebra, {{0.0, 0.40, 0.0}, {0.14, 0.13, 0.62}}, 700, "Vertebra", {0.92f, 0.90f, 0.80f}},
    {phantomLabels::Lesion, {{-0.40, -0.14, 0.14}, {0.09, 0.09, 0.09}}, 110, "Lesion", {0.20f, 0.85f, 0.95f}},
};
const Ellipsoid kBody{{0, 0, 0}, {0.85, 0.68, 0.95}};

VolumeGeometry grid(int size, double spacing, double rotation)
{
    VolumeGeometry g;
    g.dims = {size, size, size};
    g.spacing = {spacing, spacing, spacing};
    g.direction = {Vec3{std::cos(rotation), std::sin(rotation), 0}, Vec3{-std::sin(rotation), std::cos(rotation), 0},
                   Vec3{0, 0, 1}};
    const double half = (size - 1) * 0.5 * spacing;
    g.origin = (g.direction[0] + g.direction[1] + g.direction[2]) * -half;
    return g;
}

template<class T>
Result<std::shared_ptr<const LabelVolume>> paint(const VolumeGeometry& g, double halfExtent, std::uint32_t lesionId)
{
    std::vector<T> voxels(g.voxelCount(), T{0});
    for (const Structure& s : kStructures) {
        const auto id = static_cast<T>(s.id == phantomLabels::Lesion ? lesionId : s.id);
        std::size_t at = 0;
        for (int k = 0; k < g.dims[2]; ++k)
            for (int j = 0; j < g.dims[1]; ++j) {
                // walk the row incrementally: the large benchmark maps have 134 million voxels
                Vec3 p = g.voxelToPatient({0, double(j), double(k)}) * (1.0 / halfExtent);
                const Vec3 step = g.direction[0] * (g.spacing.x / halfExtent);
                for (int i = 0; i < g.dims[0]; ++i, ++at, p = p + step)
                    if (s.shape.contains(p))
                        voxels[at] = id;
            }
    }
    return LabelVolume::create(g, voxels);
}

} // namespace

Result<SegmentedPhantom> makeSegmentedPhantom(const SegmentedPhantomOptions& o)
{
    if (o.ctSize < 2 || o.labelSize < 2 || !(o.ctSpacingMm > 0))
        return makeError(ErrorCode::InvalidArgument, "invalid phantom size");
    const double halfExtent = o.ctSize * o.ctSpacingMm * 0.5;
    const VolumeGeometry ctGrid = grid(o.ctSize, o.ctSpacingMm, 0.0);
    std::vector<std::int16_t> hu(ctGrid.voxelCount());
    std::size_t at = 0;
    for (int k = 0; k < o.ctSize; ++k)
        for (int j = 0; j < o.ctSize; ++j)
            for (int i = 0; i < o.ctSize; ++i, ++at) {
                const Vec3 p = ctGrid.voxelToPatient({double(i), double(j), double(k)}) * (1.0 / halfExtent);
                std::int16_t v = kBody.contains(p) ? 0 : -1000;
                for (const Structure& s : kStructures)
                    if (s.shape.contains(p))
                        v = s.hu;
                hu[at] = v;
            }
    auto ct = ImageVolume::create(ctGrid, std::move(hu));
    if (!ct)
        return ct.error();

    const VolumeGeometry labelGrid = grid(o.labelSize, o.ctSize * o.ctSpacingMm / o.labelSize, o.labelRotation);
    const std::uint32_t lesion =
        o.labelType == LabelType::UInt32 ? phantomLabels::Lesion : phantomLabels::LesionNarrow;
    auto labels = o.labelType == LabelType::UInt8    ? paint<std::uint8_t>(labelGrid, halfExtent, lesion)
                  : o.labelType == LabelType::UInt16 ? paint<std::uint16_t>(labelGrid, halfExtent, lesion)
                                                     : paint<std::uint32_t>(labelGrid, halfExtent, lesion);
    if (!labels)
        return labels.error();

    SegmentedPhantom out;
    out.ct = std::move(ct).value();
    out.labels = std::move(labels).value();
    for (const Structure& s : kStructures) {
        SegmentationLabel l;
        l.id = s.id == phantomLabels::Lesion ? lesion : s.id;
        l.name = s.name;
        l.color = s.color;
        l.opacity = 0.6f;
        out.table.set(std::move(l));
    }
    return out;
}

} // namespace mvx
