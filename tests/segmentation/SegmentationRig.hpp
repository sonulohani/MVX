// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// The picking rig (orthographic 200x200 view, pixel = millimetre) with volume and segmentation renderers, and a CPU
// reference that answers the same questions by brute force: it samples the pixel's ray every 0.01 mm and reads the
// label at each point. It shares nothing with the shaders' voxel traversal.

#include <random>

#include <PickTestRig.hpp>

#include <mvx/segmentation/SegmentationPhantom.hpp>
#include <mvx/segmentation/SegmentationRenderer.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

namespace mvx::test {

struct SegRig : PickRig {
    std::shared_ptr<LabelVolumeLibrary> labels = std::make_shared<LabelVolumeLibrary>();
    std::shared_ptr<VolumeLibrary> volumes = std::make_shared<VolumeLibrary>();
    SegmentationRenderer* segmentation = nullptr;

    bool init(const std::function<void(EngineBuilder&)>& more = {})
    {
        return PickRig::init([&](EngineBuilder& b) {
            auto renderer = std::make_unique<SegmentationRenderer>(labels, volumes);
            segmentation = renderer.get();
            b.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor())
                .addExtractor<SegmentationComponent, SegmentationItem>(segmentationExtractor())
                .addRenderer(std::make_unique<VolumeRenderer>(volumes))
                .addRenderer(std::move(renderer));
            if (more)
                more(b);
        });
    }

    template<class T>
    LabelVolumeHandle addLabels(const VolumeGeometry& g, const std::vector<T>& voxels, LabelTable table = {})
    {
        return labels->add(LabelVolume::create(g, voxels).value(), std::move(table)).value();
    }

    Entity addSegmentation(const SegmentationComponent& c, const Transform& t = {})
    {
        const Entity e = scene.createEntity("segmentation");
        scene.addComponent<SegmentationComponent>(e, c);
        scene.setLocalTransform(e, t);
        return e;
    }
    Entity addSegmentation(LabelVolumeHandle h, const Transform& t = {})
    {
        SegmentationComponent c;
        c.labels = h;
        return addSegmentation(c, t);
    }

    [[nodiscard]] std::vector<PickHit> pickSeg(Point pixel, SegmentationPickOptions s = {}, std::uint32_t maxHits = 1)
    {
        PickOptions o = options(pixel, maxHits, PickTargets::Segmentation);
        o.query.segmentation = s;
        return pick(o);
    }
};

/// A cube of n^3 voxels of `spacing` mm centred on the origin.
inline VolumeGeometry centred(std::array<int, 3> dims, Vec3 spacing = {1, 1, 1}, Vec3 xAxis = {1, 0, 0},
                              Vec3 yAxis = {0, 1, 0})
{
    VolumeGeometry g;
    g.dims = dims;
    g.spacing = spacing;
    g.direction = {normalized(xAxis), normalized(yAxis), normalized(cross(xAxis, yAxis))};
    g.origin = (g.direction[0] * ((dims[0] - 1) * spacing.x) + g.direction[1] * ((dims[1] - 1) * spacing.y) +
                g.direction[2] * ((dims[2] - 1) * spacing.z)) *
               -0.5;
    return g;
}

/// Random blocks of a few ids on a background: many region transitions along any ray.
inline std::vector<std::uint32_t> randomRegions(const std::array<int, 3>& dims, unsigned seed, int cell,
                                                const std::vector<std::uint32_t>& ids)
{
    std::mt19937 rng(seed);
    const std::array<int, 3> c{dims[0] / cell + 1, dims[1] / cell + 1, dims[2] / cell + 1};
    std::vector<std::uint32_t> coarse(static_cast<std::size_t>(c[0]) * c[1] * c[2]);
    for (auto& v : coarse)
        v = rng() % 3 == 0 ? ids[rng() % ids.size()] : 0u;
    std::vector<std::uint32_t> out;
    for (int k = 0; k < dims[2]; ++k)
        for (int j = 0; j < dims[1]; ++j)
            for (int i = 0; i < dims[0]; ++i)
                out.push_back(coarse[static_cast<std::size_t>(i / cell) + c[0] * (j / cell + c[1] * (k / cell))]);
    return out;
}

/// One run of equal label along a ray.
struct Region {
    std::uint32_t label = 0;
    double distance = 0; ///< along the ray from its origin, at entry
    std::array<int, 3> index{};
};

/// The runs of non-background label along a world ray through a label map placed by `world`. `filter` maps a label
/// to what can be picked (0 otherwise).
inline std::vector<Region> referenceRegions(const LabelVolume& v, const Mat4& world, const Vec3& origin, const Vec3& dir,
                                            const std::function<std::uint32_t(std::uint32_t)>& filter = {},
                                            double length = 1000.0, double step = 0.01)
{
    const VolumeGeometry& g = v.geometry();
    const Mat4 toVoxel = g.patientToVoxelMatrix() * *inverse(world);
    const Vec3 o = transformPoint(toVoxel, origin);
    const Vec3 d = transformPoint(toVoxel, origin + dir) - o;
    std::vector<Region> out;
    std::uint32_t previous = 0;
    for (double t = step / 2; t < length; t += step) {
        const Vec3 p = o + d * t;
        std::uint32_t label = 0;
        std::array<int, 3> at{static_cast<int>(std::floor(p.x + 0.5)), static_cast<int>(std::floor(p.y + 0.5)),
                              static_cast<int>(std::floor(p.z + 0.5))};
        if (at[0] >= 0 && at[1] >= 0 && at[2] >= 0 && at[0] < g.dims[0] && at[1] < g.dims[1] && at[2] < g.dims[2])
            label = v.label(at[0], at[1], at[2]);
        if (label && filter)
            label = filter(label);
        if (label != previous && label != 0)
            out.push_back({label, t, at});
        previous = label;
    }
    return out;
}

} // namespace mvx::test

#define MVX_SEG_OR_SKIP(rig, ...)                                                            \
    mvx::test::SegRig rig;                                                                   \
    if (!rig.init(__VA_ARGS__)) {                                                            \
        if (qEnvironmentVariableIsSet("MVX_REQUIRE_GPU"))                                    \
            QFAIL("GPU required but unavailable");                                           \
        QSKIP("no usable Vulkan device");                                                    \
    }
