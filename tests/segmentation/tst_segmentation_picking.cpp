// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// GPU segmentation picking, checked against the CPU reference of SegmentationRig.hpp.

#include "SegmentationRig.hpp"


#include <mvx/picking/PickingSystem.hpp>

using namespace mvx;
using namespace mvx::test;

namespace {

const std::vector<std::uint32_t> kIds{1, 255, 256, 65536, 16777217, 4294967295u};

const SegmentationPickDetail& seg(const PickHit& h)
{
    const auto* d = h.as<SegmentationPickDetail>();
    Q_ASSERT(d);
    return *d;
}

SegmentationPickOptions policy(SegmentationPickPolicy p, std::uint32_t label = 0)
{
    SegmentationPickOptions o;
    o.policy = p;
    o.labelId = label;
    return o;
}

/// A rotation that leaves no voxel axis aligned with the view.
Transform tilted()
{
    Transform t;
    t.rotation = normalized(Quat{0.86, 0.31, -0.29, 0.27});
    t.translation = {3.3, -2.1, 1.7};
    return t;
}

/// The reported voxel is where the ray enters the reference's region: it has the label, the hit lies on it, and it
/// is the reference's voxel or, where the ray only clips a corner (shorter than the reference's sample step), its
/// neighbour.
bool entersAt(const SegmentationPickDetail& d, const LabelVolume& v, const Region& r)
{
    const double at[3]{d.voxel.x, d.voxel.y, d.voxel.z};
    for (std::size_t a = 0; a < 3; ++a)
        if (std::abs(at[a] - d.voxelIndex[a]) > 0.5 + 2e-3 || std::abs(d.voxelIndex[a] - r.index[a]) > 1)
            return false;
    return v.label(d.voxelIndex[0], d.voxelIndex[1], d.voxelIndex[2]) == r.label;
}

/// The world ray of a pixel of the rig's orthographic camera.
std::pair<Vec3, Vec3> rayOf(Point p)
{
    const auto [x, y] = PickRig::worldAt(p);
    return {{x, y, 500}, {0, 0, -1}};
}

} // namespace

class SegmentationPickingTest : public QObject {
    Q_OBJECT
private slots:
    void idsOfEveryWidthAreExact_data()
    {
        QTest::addColumn<int>("bytes");
        QTest::newRow("uint8") << 1;
        QTest::newRow("uint16") << 2;
        QTest::newRow("uint32") << 4;
    }
    void idsOfEveryWidthAreExact()
    {
        QFETCH(int, bytes);
        MVX_SEG_OR_SKIP(rig);
        const std::vector<std::uint32_t> ids =
            bytes == 1 ? std::vector<std::uint32_t>{1, 2, 127, 128, 254, 255}
            : bytes == 2 ? std::vector<std::uint32_t>{1, 256, 4095, 32768, 65534, 65535}
                         : std::vector<std::uint32_t>{65536, 16777216, 16777217, 16777219, 2147483648u, 4294967295u};
        // 6 x 1 x 1 voxels of 20 mm, one id each
        const VolumeGeometry g = centred({6, 1, 1}, {20, 20, 20});
        LabelVolumeHandle h;
        if (bytes == 1)
            h = rig.addLabels(g, std::vector<std::uint8_t>(ids.begin(), ids.end()));
        else if (bytes == 2)
            h = rig.addLabels(g, std::vector<std::uint16_t>(ids.begin(), ids.end()));
        else
            h = rig.addLabels(g, ids);
        SegmentationComponent c;
        c.labels = h;
        c.mode = SegmentationViewMode::Slice;
        const Entity e = rig.addSegmentation(c);
        for (int i = 0; i < 6; ++i) {
            const auto hits = rig.pickSeg(PickRig::pixelAt(-50 + 20 * i, 0.5));
            QCOMPARE(hits.size(), std::size_t{1});
            QCOMPARE(hits[0].entity, e);
            QCOMPARE(hits[0].surface, PickSurface::SegmentationSlice);
            QCOMPARE(seg(hits[0]).labelId, ids[std::size_t(i)]);
            QCOMPARE(seg(hits[0]).voxelIndex, (std::array<int, 3>{i, 0, 0}));
            QCOMPARE(seg(hits[0]).color, defaultLabelColor(ids[std::size_t(i)]));
        }
        MVX_VERIFY_CLEAN(rig);
    }

    void slicesMatchTheReference_data()
    {
        QTest::addColumn<double>("nx");
        QTest::addColumn<double>("ny");
        QTest::addColumn<double>("nz");
        QTest::newRow("axial") << 0.0 << 0.0 << 1.0;
        QTest::newRow("oblique") << 0.3 << -0.5 << 0.81;
        QTest::newRow("steep oblique") << 0.7 << 0.2 << 0.69;
    }
    void slicesMatchTheReference()
    {
        QFETCH(double, nx);
        QFETCH(double, ny);
        QFETCH(double, nz);
        MVX_SEG_OR_SKIP(rig);
        // anisotropic voxels, axes rotated against patient space, entity rotated against the world
        const VolumeGeometry g = centred({41, 33, 19}, {1.7, 2.3, 4.1}, {0.8, 0.6, 0}, {-0.6, 0.8, 0});
        const auto voxels = randomRegions(g.dims, 7, 4, kIds);
        const auto h = rig.addLabels(g, voxels);
        SegmentationComponent c;
        c.labels = h;
        c.mode = SegmentationViewMode::Slice;
        c.slice = {{1.5, -2.5, 3.5}, normalized(Vec3{nx, ny, nz})};
        const Transform t = tilted();
        rig.addSegmentation(c, t);
        const Mat4 world = t.toMatrix();
        const Mat4 toPatient = *inverse(world);
        const auto volume = rig.labels->snapshot(h).volume;

        std::mt19937 rng(11);
        int hitCount = 0;
        for (int n = 0; n < 200; ++n) {
            const Point pixel(60 + int(rng() % 80), 60 + int(rng() % 80));
            const auto [origin, dir] = rayOf(pixel);
            const Vec3 o = transformPoint(toPatient, origin), d = transformPoint(toPatient, origin + dir) - o;
            const double s = dot(c.slice.normal, c.slice.point - o) / dot(c.slice.normal, d);
            const Vec3 patient = o + d * s;
            const Vec3 voxel = g.patientToVoxel(patient);
            // a pick on a voxel face may go either way
            const auto nearFace = [](double v) { return std::abs(v - std::floor(v) - 0.5) < 1e-3; };
            if (nearFace(voxel.x) || nearFace(voxel.y) || nearFace(voxel.z))
                continue;
            const auto expected = volume->labelAt(patient);
            const auto hits = rig.pickSeg(pixel);
            if (!expected || *expected == 0) {
                QCOMPARE(hits.size(), std::size_t{0});
                continue;
            }
            QCOMPARE(hits.size(), std::size_t{1});
            const auto& d0 = seg(hits[0]);
            QCOMPARE(d0.labelId, *expected);
            QVERIFY(close(d0.patientPosition, patient, 2e-3));
            QVERIFY(close(d0.voxel, voxel, 2e-3));
            QVERIFY(close(hits[0].position, origin + dir * s, 2e-3));
            QCOMPARE(volume->label(d0.voxelIndex[0], d0.voxelIndex[1], d0.voxelIndex[2]), *expected);
            QVERIFY(hits[0].hasNormal);
            ++hitCount;
        }
        QVERIFY(hitCount > 20);
        MVX_VERIFY_CLEAN(rig);
    }

    void threeDimensionalPicksMatchTheReference_data()
    {
        QTest::addColumn<bool>("rotated");
        QTest::addColumn<int>("cell");
        QTest::newRow("axis aligned") << false << 4;
        QTest::newRow("rotated") << true << 4;
        QTest::newRow("sparse, rotated") << true << 1;
    }
    void threeDimensionalPicksMatchTheReference()
    {
        QFETCH(bool, rotated);
        QFETCH(int, cell);
        MVX_SEG_OR_SKIP(rig);
        const VolumeGeometry g = centred({67, 45, 39}, {1.3, 1.9, 2.2});
        auto voxels = randomRegions(g.dims, 3, cell, kIds);
        if (cell == 1) // mostly background, so that empty blocks are skipped
            for (std::size_t i = 0; i < voxels.size(); ++i)
                if (i % 97 != 0)
                    voxels[i] = 0;
        const auto h = rig.addLabels(g, voxels);
        const Transform t = rotated ? tilted() : Transform{};
        rig.addSegmentation(h, t);
        const auto volume = rig.labels->snapshot(h).volume;

        std::mt19937 rng(5);
        int compared = 0;
        for (int n = 0; n < 120; ++n) {
            const Point pixel(65 + int(rng() % 70), 65 + int(rng() % 70));
            const auto [origin, dir] = rayOf(pixel);
            auto regions = referenceRegions(*volume, t.toMatrix(), origin, dir);
            const auto first = rig.pickSeg(pixel);
            const auto all = rig.pickSeg(pixel, policy(SegmentationPickPolicy::AllRegions), 8);
            if (regions.empty()) {
                QVERIFY(first.empty() && all.empty());
                continue;
            }
            QVERIFY(!first.empty());
            QCOMPARE(seg(first[0]).labelId, regions[0].label);
            QVERIFY(entersAt(seg(first[0]), *volume, regions[0]));
            QVERIFY(std::abs(first[0].distance - regions[0].distance) < 0.03);
            QCOMPARE(all.size(), std::min<std::size_t>(regions.size(), 8));
            for (std::size_t i = 0; i < all.size(); ++i) {
                QCOMPARE(seg(all[i]).labelId, regions[i].label);
                QVERIFY(entersAt(seg(all[i]), *volume, regions[i]));
                QVERIFY(std::abs(all[i].distance - regions[i].distance) < 0.03);
            }
            ++compared;
        }
        QVERIFY(compared > 30);
        MVX_VERIFY_CLEAN(rig);
    }

    void perspectiveCameraUsesTheSameRay()
    {
        MVX_SEG_OR_SKIP(rig);
        CameraComponent c;
        c.fovY = radians(30);
        c.nearPlane = 10;
        rig.scene.addComponent<CameraComponent>(rig.camera, c);
        const VolumeGeometry g = centred({64, 64, 64});
        const auto h = rig.addLabels(g, randomRegions(g.dims, 21, 6, kIds));
        rig.addSegmentation(h, tilted());
        const auto volume = rig.labels->snapshot(h).volume;
        const Vec3 eye{0, 0, 500};
        const double half = std::tan(radians(15));
        int compared = 0;
        for (int px = 80; px <= 120; px += 8) {
            for (int py = 80; py <= 120; py += 8) {
                const double x = ((px + 0.5) / kViewSize * 2 - 1) * half, y = (1 - (py + 0.5) / kViewSize * 2) * half;
                const Vec3 dir = normalized(Vec3{x, y, -1});
                const auto regions = referenceRegions(*volume, tilted().toMatrix(), eye, dir);
                const auto hits = rig.pickSeg(Point(px, py));
                QCOMPARE(hits.empty(), regions.empty());
                if (hits.empty())
                    continue;
                QCOMPARE(seg(hits[0]).labelId, regions[0].label);
                QVERIFY(entersAt(seg(hits[0]), *volume, regions[0]));
                QVERIFY(std::abs(hits[0].distance - regions[0].distance) < 0.05);
                ++compared;
            }
        }
        QVERIFY(compared > 10);
    }

    void policies()
    {
        MVX_SEG_OR_SKIP(rig);
        // along -z from the top: 2 voxels background, label 1, label 2 (touching), background, label 1, label 3
        const std::vector<std::uint16_t> column{3, 1, 0, 2, 1, 0, 0}; // k = 0 (bottom) .. 6 (top)
        std::vector<std::uint16_t> voxels;
        for (int k = 0; k < 7; ++k)
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i)
                    voxels.push_back(column[std::size_t(k)]);
        const auto h = rig.addLabels(centred({4, 4, 7}, {10, 10, 10}), voxels);
        const Entity e = rig.addSegmentation(h);
        const Point centre = PickRig::pixelAt(1, 1);
        // voxel k spans z = 10k - 35 .. 10k - 25; the camera is at z = 500
        const auto zOfTop = [](int k) { return 10.0 * k - 25; };

        auto hits = rig.pickSeg(centre);
        QCOMPARE(seg(hits.at(0)).labelId, 1u);
        QCOMPARE(seg(hits[0]).voxelIndex[2], 4);
        QVERIFY(std::abs(hits[0].position.z - zOfTop(4)) < 1e-3);
        QVERIFY(close(hits[0].normal, {0, 0, 1}));
        QCOMPARE(hits[0].surface, PickSurface::Segmentation);
        QCOMPARE(hits[0].entity, e);

        hits = rig.pickSeg(centre, policy(SegmentationPickPolicy::SpecificLabel, 3));
        QCOMPARE(seg(hits.at(0)).labelId, 3u);
        QVERIFY(std::abs(hits[0].position.z - zOfTop(0)) < 1e-3);
        QVERIFY(rig.pickSeg(centre, policy(SegmentationPickPolicy::SpecificLabel, 9)).empty());

        hits = rig.pickSeg(centre, policy(SegmentationPickPolicy::FirstBoundary));
        QCOMPARE(seg(hits.at(0)).labelId, 1u);
        QCOMPARE(seg(hits[0]).previousLabelId, 0u);

        hits = rig.pickSeg(centre, policy(SegmentationPickPolicy::AllRegions), 16);
        QCOMPARE(hits.size(), std::size_t{4});
        const std::uint32_t order[]{1, 2, 1, 3};
        const std::uint32_t before[]{0, 1, 0, 1};
        for (std::size_t i = 0; i < 4; ++i) {
            QCOMPARE(seg(hits[i]).labelId, order[i]);
            QCOMPARE(seg(hits[i]).previousLabelId, before[i]);
        }
        QCOMPARE(rig.pickSeg(centre, policy(SegmentationPickPolicy::AllRegions), 2).size(), std::size_t{2});
        auto limited = policy(SegmentationPickPolicy::AllRegions);
        limited.maxRegions = 3;
        QCOMPARE(rig.pickSeg(centre, limited, 16).size(), std::size_t{3});
        // one hit per segmentation for the other policies
        QCOMPARE(rig.pickSeg(centre, {}, 16).size(), std::size_t{1});
        MVX_VERIFY_CLEAN(rig);
    }

    void boundaryWhenTheRayStartsInsideARegion()
    {
        MVX_SEG_OR_SKIP(rig);
        std::vector<std::uint8_t> voxels{2, 1}; // bottom 2, top 1: the ray enters the box inside label 1
        const auto h = rig.addLabels(centred({1, 1, 2}, {20, 20, 20}), voxels);
        rig.addSegmentation(h);
        const Point centre = PickRig::pixelAt(1, 1);
        QCOMPARE(seg(rig.pickSeg(centre).at(0)).labelId, 1u);
        const auto boundary = rig.pickSeg(centre, policy(SegmentationPickPolicy::FirstBoundary));
        QCOMPARE(seg(boundary.at(0)).labelId, 2u);
        QCOMPARE(seg(boundary[0]).previousLabelId, 1u);
        QVERIFY(std::abs(boundary[0].position.z) < 1e-3);

        // label 1 then background: the labelled side of the face is reported
        QVERIFY(rig.labels->update(h, LabelVolume::create(centred({1, 1, 2}, {20, 20, 20}),
                                                          std::vector<std::uint8_t>{0, 1}).value()));
        const auto exit = rig.pickSeg(centre, policy(SegmentationPickPolicy::FirstBoundary));
        QCOMPARE(seg(exit.at(0)).labelId, 1u);
        QCOMPARE(seg(exit[0]).voxelIndex[2], 1);
        MVX_VERIFY_CLEAN(rig);
    }

    void backgroundAndOutOfBounds()
    {
        MVX_SEG_OR_SKIP(rig);
        const auto h = rig.addLabels(centred({2, 1, 1}, {20, 20, 20}), std::vector<std::uint8_t>{0, 1});
        SegmentationComponent c;
        c.labels = h;
        c.mode = SegmentationViewMode::Slice;
        const Entity e = rig.addSegmentation(c);
        const Point background = PickRig::pixelAt(-10, 0.5), outside = PickRig::pixelAt(60, 0.5);
        QVERIFY(rig.pickSeg(background).empty());
        QVERIFY(rig.pickSeg(outside).empty());
        SegmentationPickOptions with;
        with.includeBackground = true;
        const auto hits = rig.pickSeg(background, with);
        QCOMPARE(hits.size(), std::size_t{1});
        QCOMPARE(seg(hits[0]).labelId, 0u);
        QCOMPARE(seg(hits[0]).voxelIndex, (std::array<int, 3>{0, 0, 0}));
        QVERIFY(rig.pickSeg(outside, with).empty());
        QVERIFY(rig.pickSeg(Point(-1, 5)).empty());
        QVERIFY(rig.pickSeg(Point(5, kViewSize)).empty());
        // the plane misses the map
        rig.scene.patchComponent<SegmentationComponent>(e, [](SegmentationComponent& s) { s.slice.point = {0, 0, 50}; });
        QVERIFY(rig.pickSeg(PickRig::pixelAt(10, 0.5)).empty());
    }

    void visibilityPickabilityAndOpacity()
    {
        MVX_SEG_OR_SKIP(rig);
        const std::vector<std::uint8_t> voxels{3, 2, 1}; // along z, the camera sees 1 first
        LabelTable table;
        table.set({1, "top"});
        table.set({2, "middle"});
        table.set({3, "bottom"});
        const auto h = rig.addLabels(centred({1, 1, 3}, {20, 20, 20}), voxels, table);
        const Entity e = rig.addSegmentation(h);
        const Point centre = PickRig::pixelAt(1, 1);
        const auto first = [&](SegmentationPickOptions o = {}) {
            const auto hits = rig.pickSeg(centre, o);
            return hits.empty() ? 0u : seg(hits[0]).labelId;
        };
        const auto change = [&](std::uint32_t id, auto&& edit) {
            SegmentationLabel l = rig.labels->snapshot(h).table->resolve(id);
            edit(l);
            QVERIFY(rig.labels->setLabel(h, l));
        };
        QCOMPARE(first(), 1u);
        change(1, [](SegmentationLabel& l) { l.visible = false; });
        QCOMPARE(first(), 2u);
        change(2, [](SegmentationLabel& l) { l.pickable = false; });
        QCOMPARE(first(), 3u);
        change(2, [](SegmentationLabel& l) { l.pickable = true; l.opacity = 0; });
        QCOMPARE(first(), 3u);
        SegmentationPickOptions transparent;
        transparent.includeTransparent = true;
        QCOMPARE(first(transparent), 2u);
        QCOMPARE(rig.segmentation->textureUploads(), std::uint64_t{1}); // table changes never re-upload voxels

        // the whole segmentation: entity opacity, visibility, layers
        rig.scene.patchComponent<SegmentationComponent>(e, [](SegmentationComponent& s) { s.opacity = 0; });
        QCOMPARE(first(), 0u);
        rig.scene.patchComponent<SegmentationComponent>(e, [](SegmentationComponent& s) { s.opacity = 1; });
        rig.scene.setVisible(e, false);
        QCOMPARE(first(), 0u);
        rig.scene.setVisible(e, true);
        rig.scene.addComponent<RenderLayerComponent>(e, RenderLayerComponent{4u});
        PickOptions o = rig.options(centre, 1, PickTargets::Segmentation);
        o.layerMask = 1u;
        QVERIFY(rig.pick(o).empty());
        o.layerMask = 4u;
        QCOMPARE(rig.pick(o).size(), std::size_t{1});
        // not asked for, not returned: Engine::pick* keeps its surface-only default
        o.query.targets = PickTargets::Geometry;
        QVERIFY(rig.pick(o).empty());
        o.query.targets = PickTargets::Volumes;
        QVERIFY(rig.pick(o).empty());
        MVX_VERIFY_CLEAN(rig);
    }

    void clipPlanesCutTheSegmentation()
    {
        MVX_SEG_OR_SKIP(rig);
        const auto h = rig.addLabels(centred({1, 1, 3}, {20, 20, 20}), std::vector<std::uint8_t>{3, 2, 1});
        rig.addSegmentation(h);
        PickOptions o = rig.options(PickRig::pixelAt(1, 1), 1, PickTargets::Segmentation);
        o.clipPlanes = {ClipPlane{{0, 0, -1}, 0.0f}}; // keep z <= 0: cuts through the middle voxel
        auto hits = rig.pick(o);
        QCOMPARE(seg(hits.at(0)).labelId, 2u);
        QVERIFY(std::abs(hits[0].position.z) < 1e-3);
        o.clipPlanes = {ClipPlane{{0, 0, -1}, -15.0f}}; // keep z <= -15
        QCOMPARE(seg(rig.pick(o).at(0)).labelId, 3u);
        MVX_VERIFY_CLEAN(rig);
    }

    void overlappingSegmentationsAreDeterministic()
    {
        MVX_SEG_OR_SKIP(rig);
        const VolumeGeometry g = centred({4, 4, 4}, {10, 10, 10});
        const auto one = rig.addLabels(g, std::vector<std::uint8_t>(64, 1));
        const auto two = rig.addLabels(g, std::vector<std::uint8_t>(64, 2));
        SegmentationComponent c;
        c.mode = SegmentationViewMode::Slice;
        c.labels = one;
        const Entity a = rig.addSegmentation(c);
        c.labels = two;
        const Entity b = rig.addSegmentation(c);
        const Point centre = PickRig::pixelAt(1, 1);
        // the same plane twice: the one drawn on top is first, by render priority then by creation order
        for (int n = 0; n < 5; ++n) {
            const auto hits = rig.pickSeg(centre, {}, 4);
            QCOMPARE(hits.size(), std::size_t{2});
            QCOMPARE(hits[0].entity, b);
            QCOMPARE(hits[1].entity, a);
        }
        rig.scene.addComponent<RenderPropertiesComponent>(a, RenderPropertiesComponent{.renderPriority = 3});
        QCOMPARE(rig.pickSeg(centre, {}, 4).at(0).entity, a);
        QCOMPARE(rig.pickSeg(centre).at(0).entity, a);

        // apart in depth: the nearer first, whatever the priority
        rig.scene.patchComponent<SegmentationComponent>(a, [](SegmentationComponent& s) { s.slice.point = {0, 0, -5}; });
        const auto hits = rig.pickSeg(centre, {}, 4);
        QCOMPARE(hits[0].entity, b);
        QCOMPARE(hits[1].entity, a);
        MVX_VERIFY_CLEAN(rig);
    }

    void mixesWithMeshes()
    {
        MVX_SEG_OR_SKIP(rig);
        const auto h = rig.addLabels(centred({4, 4, 4}, {10, 10, 10}), std::vector<std::uint8_t>(64, 1));
        const Entity segmentation = rig.addSegmentation(h);
        const Entity front = rig.addMesh(quad(15), Transform::fromTranslation({0, 0, 40}), {}, 1.0f);
        const Entity back = rig.addMesh(quad(15), Transform::fromTranslation({0, 0, 0}));
        const auto hits = rig.pick(PickRig::pixelAt(1, 1), 8);
        QCOMPARE(hits.size(), std::size_t{3});
        QCOMPARE(hits[0].entity, front);
        QCOMPARE(hits[1].entity, segmentation); // its front face is at z = 20
        QCOMPARE(hits[2].entity, back);
        MVX_VERIFY_CLEAN(rig);
    }

    void sourceImageIntensityAndRegistration_data()
    {
        QTest::addColumn<bool>("ras");
        QTest::newRow("LPS labels") << false;
        QTest::newRow("RAS labels") << true;
    }
    void sourceImageIntensityAndRegistration()
    {
        QFETCH(bool, ras);
        MVX_SEG_OR_SKIP(rig);
        SegmentedPhantomOptions o; // CT 2 mm, labels on a finer grid turned against it
        o.labelSize = 130;
        o.labelRotation = 0.35;
        const auto phantom = makeSegmentedPhantom(o).value();
        auto labelVolume = phantom.labels;
        if (ras) {
            VolumeGeometry g = phantom.labels->geometry().convertedTo(PatientFrame::RAS);
            const auto bytes = phantom.labels->bytes();
            labelVolume = LabelVolume::createRaw(g, phantom.labels->type(), {bytes.begin(), bytes.end()}).value();
        }
        const auto h = rig.labels->add(labelVolume, phantom.table).value();
        const auto ct = rig.volumes->add(phantom.ct).value();
        SegmentationComponent c;
        c.labels = h;
        c.sourceVolume = ct;
        c.mode = SegmentationViewMode::Slice;
        c.slice = {{0, 0, 19}, {0, 0, 1}};
        rig.addSegmentation(c);

        int labelled = 0;
        for (int x = -90; x <= 90; x += 9) {
            for (int y = -90; y <= 90; y += 9) {
                const Point pixel = PickRig::pixelAt(x, y);
                const auto [wx, wy] = PickRig::worldAt(pixel);
                const Vec3 p{wx, wy, 19}; // LPS patient = world
                const std::uint32_t expected = phantom.labels->labelAt(p).value_or(0);
                const auto hits = rig.pickSeg(pixel);
                if (expected == 0) {
                    QVERIFY(hits.empty());
                    continue;
                }
                const auto& d = seg(hits.at(0));
                QCOMPARE(d.labelId, expected);
                QCOMPARE(QString::fromStdString(d.name),
                         QString::fromStdString(phantom.table.find(expected)->name));
                QVERIFY(close(d.patientPosition, p, 2e-3));
                QVERIFY(d.sourceVolume && *d.sourceVolume == ct);
                const Vec3 voxel = phantom.ct->geometry().patientToVoxel(p);
                QVERIFY(close(*d.sourceVoxel, voxel, 2e-3));
                const std::array<int, 3> index{int(std::floor(voxel.x + 0.5)), int(std::floor(voxel.y + 0.5)),
                                               int(std::floor(voxel.z + 0.5))};
                QCOMPARE(*d.sourceVoxelIndex, index);
                QCOMPARE(*d.sourceImageValue, phantom.ct->value(index[0], index[1], index[2]));
                ++labelled;
            }
        }
        QVERIFY(labelled > 30);
        MVX_VERIFY_CLEAN(rig);
    }

    void sourceImageCopiesElsewhereDoNotMisregister()
    {
        MVX_SEG_OR_SKIP(rig);
        const VolumeGeometry g = centred({4, 4, 4}, {10, 10, 10});
        std::vector<std::int16_t> image;
        for (int n = 0; n < 64; ++n)
            image.push_back(std::int16_t(n % 4)); // the value is the i index
        const auto ct = rig.volumes->add(ImageVolume::create(g, image).value()).value();
        const auto h = rig.addLabels(g, std::vector<std::uint8_t>(64, 1));
        SegmentationComponent c;
        c.labels = h;
        c.sourceVolume = ct;
        c.mode = SegmentationViewMode::Slice;
        rig.addSegmentation(c);
        const auto copy = [&](double x) {
            VolumeComponent v;
            v.volume = ct;
            v.mode = VolumeRenderMode::Slice;
            const Entity e = rig.scene.createEntity("copy");
            rig.scene.addComponent<VolumeComponent>(e, v);
            rig.scene.setLocalTransform(e, Transform::fromTranslation({x, 0, 0}));
            return e;
        };
        const auto value = [&] {
            const auto hits = rig.pickSeg(PickRig::pixelAt(5, 0.5)); // i = 2
            return hits.empty() ? std::optional<double>() : seg(hits[0]).sourceImageValue;
        };
        QCOMPARE(value(), std::optional<double>(2)); // not shown at all: registered with the labels
        const Entity first = copy(-10);              // the only copy: its transform is the registration
        QCOMPARE(value(), std::optional<double>(3));
        copy(30);                                    // two different placements: neither is guessed
        QCOMPARE(value(), std::optional<double>(2));
        rig.scene.setLocalTransform(first, Transform{}); // one shares the transform
        QCOMPARE(value(), std::optional<double>(2));
    }

    void labelsVolumeHitsOnRequest()
    {
        MVX_SEG_OR_SKIP(rig);
        const auto phantom = makeSegmentedPhantom().value();
        const auto h = rig.labels->add(phantom.labels, phantom.table).value();
        const auto ct = rig.volumes->add(phantom.ct).value();
        VolumeComponent v;
        v.volume = ct;
        v.mode = VolumeRenderMode::Slice;
        v.transferFunction = TransferFunction::opaqueGrayscale();
        const Entity image = rig.scene.createEntity("ct");
        rig.scene.addComponent<VolumeComponent>(image, v);
        SegmentationComponent c;
        c.labels = h;
        c.sourceVolume = ct;
        c.mode = SegmentationViewMode::Slice;
        const Entity overlay = rig.addSegmentation(c);

        const Vec3 liver{-0.34 * 96 + 14, -0.10 * 96, 0};
        const Point pixel = PickRig::pixelAt(liver.x, liver.y);
        PickOptions o = rig.options(pixel, 4);
        auto hits = rig.pick(o);
        QCOMPARE(hits.size(), std::size_t{2});
        QCOMPARE(hits[0].entity, overlay); // drawn over the image on the same plane
        QCOMPARE(hits[1].entity, image);
        QVERIFY(!hits[1].as<VolumePickDetail>()->label);

        o.query.segmentation.annotateVolumeHits = true;
        o.query.targets = PickTargets::Volumes; // no segmentation hit needed for the annotation
        hits = rig.pick(o);
        QCOMPARE(hits.size(), std::size_t{1});
        const auto& label = hits[0].as<VolumePickDetail>()->label;
        QVERIFY(label.has_value());
        QCOMPARE(label->labelId, phantomLabels::Liver);
        QCOMPARE(label->entity, overlay);
        QCOMPARE(QString::fromStdString(label->name), QStringLiteral("Liver"));
        QCOMPARE(hits[0].as<VolumePickDetail>()->value, 60.0);

        SegmentationLabel hidden = *phantom.table.find(phantomLabels::Liver);
        hidden.visible = false;
        QVERIFY(rig.labels->setLabel(h, hidden));
        hits = rig.pick(o);
        QCOMPARE(hits[0].as<VolumePickDetail>()->label->labelId, 0u);
        MVX_VERIFY_CLEAN(rig);
    }

    void revisionsAndStaleness()
    {
        MVX_SEG_OR_SKIP(rig);
        const VolumeGeometry g = centred({4, 4, 4}, {10, 10, 10});
        const auto h = rig.addLabels(g, std::vector<std::uint8_t>(64, 1));
        rig.addSegmentation(h);
        const Point centre = PickRig::pixelAt(1, 1);
        const auto before = seg(rig.pickSeg(centre).at(0));
        QVERIFY(!isStale(before, *rig.labels));
        QVERIFY(rig.labels->update(h, LabelVolume::create(g, std::vector<std::uint8_t>(64, 2)).value()));
        QVERIFY(isStale(before, *rig.labels));
        const auto after = seg(rig.pickSeg(centre).at(0));
        QCOMPARE(after.labelId, 2u);
        QVERIFY(after.revision > before.revision);
        QCOMPARE(rig.segmentation->textureUploads(), std::uint64_t{2});
        QVERIFY(rig.labels->setLabel(h, {2, "two"}));
        QVERIFY(isStale(after, *rig.labels));
        QVERIFY(rig.labels->remove(h));
        QVERIFY(isStale(after, *rig.labels));
        QVERIFY(rig.pickSeg(centre).empty());
        MVX_VERIFY_CLEAN(rig);
    }

    void updateWhileAPickIsInFlight()
    {
        MVX_SEG_OR_SKIP(rig);
        const VolumeGeometry g = centred({64, 64, 64});
        const auto h = rig.addLabels(g, std::vector<std::uint8_t>(64 * 64 * 64, 1));
        rig.addSegmentation(h);
        PickingSystem picking(*rig.engine);
        std::vector<PickResult> results;
        PickRequest r;
        r.snapshot = rig.engine->extract(rig.scene);
        r.camera = rig.camera;
        r.options = rig.options(PickRig::pixelAt(1, 1), 1, PickTargets::Segmentation);
        QVERIFY(picking.request(r, [&](const PickResult& p) { results.push_back(p); }));
        picking.update(); // recorded and submitted, not necessarily answered
        // replace, then remove, the map while the GPU may still be reading it
        QVERIFY(rig.labels->update(h, LabelVolume::create(g, std::vector<std::uint8_t>(64 * 64 * 64, 2)).value()));
        QVERIFY(picking.request(r, [&](const PickResult& p) { results.push_back(p); }));
        picking.update();
        QVERIFY(rig.labels->remove(h));
        QVERIFY(picking.flush());
        QCOMPARE(results.size(), std::size_t{2});
        const auto& first = seg(results[0].hits.at(0));
        QCOMPARE(first.labelId, 1u); // the revision that was current when it was recorded
        QCOMPARE(seg(results[1].hits.at(0)).labelId, 2u);
        QVERIFY(seg(results[1].hits[0]).revision > first.revision);
        QVERIFY(isStale(first, *rig.labels));
        MVX_VERIFY_CLEAN(rig);
    }

    void asynchronousRequests()
    {
        MVX_SEG_OR_SKIP(rig);
        const VolumeGeometry g = centred({64, 64, 64});
        const auto h = rig.addLabels(g, randomRegions(g.dims, 9, 8, kIds));
        rig.addSegmentation(h);
        rig.addMesh(quad(10), Transform::fromTranslation({0, 0, 60}));
        const auto snapshot = rig.engine->extract(rig.scene);
        PickingSystem picking(*rig.engine);

        std::vector<std::pair<Point, std::vector<PickHit>>> expected;
        for (int i = 0; i < 40; ++i) {
            const Point p(72 + i, 80 + i / 2);
            expected.emplace_back(p, rig.pick(rig.options(p, 4)));
        }
        std::vector<PickResult> results;
        for (const auto& [p, hits] : expected) {
            PickRequest r;
            r.snapshot = snapshot;
            r.camera = rig.camera;
            r.options = rig.options(p, 4);
            r.view = std::uint64_t(p.x() % 3);
            QVERIFY(picking.request(r, [&](const PickResult& x) { results.push_back(x); }));
        }
        QVERIFY(picking.cancel(1));
        QVERIFY(picking.flush());
        QCOMPARE(results.size(), expected.size());
        for (const PickResult& result : results) {
            const auto& want = expected.at(result.id - 1).second;
            if (result.id == 1) {
                QCOMPARE(result.status, PickStatus::Cancelled);
                continue;
            }
            QCOMPARE(result.status, PickStatus::Completed);
            QCOMPARE(result.hits.size(), want.size());
            for (std::size_t i = 0; i < want.size(); ++i) {
                QCOMPARE(result.hits[i].entity, want[i].entity);
                QVERIFY(close(result.hits[i].position, want[i].position));
            }
        }
        QCOMPARE(picking.stats().completed, std::uint64_t{39});
        QCOMPARE(rig.segmentation->textureUploads(), std::uint64_t{1});

        // hovering: only the newest queued position is answered
        results.clear();
        for (int i = 0; i < 5; ++i) {
            PickRequest r;
            r.snapshot = snapshot;
            r.camera = rig.camera;
            r.options = rig.options(Point(90 + i, 100), 1);
            r.coalesceKey = 1;
            QVERIFY(picking.request(r, [&](const PickResult& x) { results.push_back(x); }));
        }
        QVERIFY(picking.flush());
        QCOMPARE(std::count_if(results.begin(), results.end(),
                               [](const PickResult& x) { return x.status == PickStatus::Completed; }),
                 1);
        MVX_VERIFY_CLEAN(rig);
    }

    void mapsBeyondTheDeviceLimitAreReportedUnsupported()
    {
        MVX_SEG_OR_SKIP(rig);
        const int limit = rig.engine->graphics().rhi()->resourceLimit(rhi::ResourceLimit::Texture3DSizeMax);
        const auto h = rig.addLabels(centred({limit + 1, 1, 1}, {0.01, 10, 10}),
                                     std::vector<std::uint8_t>(std::size_t(limit) + 1, 1));
        rig.addSegmentation(h);
        QVERIFY(!SegmentationRenderer::supports(rig.engine->graphics(), *rig.labels->snapshot(h).volume));
        const auto r = rig.engine->pickHits(rig.engine->extract(rig.scene), rig.camera,
                                            rig.options(PickRig::pixelAt(1, 1), 1));
        QVERIFY(!r);
        QVERIFY(QString::fromStdString(r.error().message).contains("3D texture limit"));
        PickingSystem picking(*rig.engine);
        PickResult result;
        PickRequest request;
        request.snapshot = rig.engine->extract(rig.scene);
        request.camera = rig.camera;
        request.options = rig.options(PickRig::pixelAt(1, 1), 1);
        QVERIFY(picking.request(request, [&](const PickResult& x) { result = x; }));
        QVERIFY(picking.flush());
        QCOMPARE(result.status, PickStatus::Failed);
        QVERIFY(QString::fromStdString(result.error).contains("3D texture limit"));
        MVX_VERIFY_CLEAN(rig);
    }

    void gpuMemoryIsSharedAndReleased()
    {
        MVX_SEG_OR_SKIP(rig);
        const auto before = rig.engine->graphics().trackedGpuBytes();
        const VolumeGeometry g = centred({64, 64, 64});
        const auto h = rig.addLabels(g, std::vector<std::uint16_t>(64 * 64 * 64, 1));
        SegmentationComponent c;
        c.labels = h;
        const Entity a = rig.addSegmentation(c);
        const Entity b = rig.addSegmentation(c);
        for (int i = 0; i < 10; ++i)
            QCOMPARE(rig.pickSeg(PickRig::pixelAt(1, 1), {}, 4).size(), std::size_t{2});
        QCOMPARE(rig.segmentation->textureUploads(), std::uint64_t{1});
        QVERIFY(rig.engine->graphics().trackedGpuBytes() >= before + 64 * 64 * 64 * 2);
        QVERIFY(rig.engine->pickMemoryBytes() > 0);
        QVERIFY(rig.scene.destroyEntity(a));
        QVERIFY(rig.scene.destroyEntity(b));
        rig.engine->releaseGpuResources();
        QCOMPARE(rig.engine->graphics().trackedGpuBytes(), before);
        rig.engine->restoreGpuResources();
        rig.addSegmentation(h);
        QCOMPARE(rig.pickSeg(PickRig::pixelAt(1, 1)).size(), std::size_t{1});
        MVX_VERIFY_CLEAN(rig);
    }
};

QTEST_GUILESS_MAIN(SegmentationPickingTest)
#include "tst_segmentation_picking.moc"
