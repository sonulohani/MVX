// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Volume, MPR and streamed volume picking against a sphere phantom: 1000 HU inside 30 mm, -1000 HU outside.

#include <QtTest>

#include <chrono>
#include <thread>

#include <PickTestRig.hpp>

#include <mvx/imaging/Phantom.hpp>
#include <mvx/volume/StreamingVolumeRenderer.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

using namespace mvx;
using namespace mvx::test;

namespace {

constexpr double kRadius = 30.0;

struct Volumes {
    std::shared_ptr<VolumeLibrary> library = std::make_shared<VolumeLibrary>();
    std::shared_ptr<BrickedVolumeLibrary> bricks = std::make_shared<BrickedVolumeLibrary>();
    std::shared_ptr<const ImageVolume> sphere =
        makeSpherePhantom({64, 64, 64}, {2, 2, 2}, kRadius, 1000, -1000).value();
    VolumeHandle handle = library->add(sphere).value();

    auto setup()
    {
        return [this](EngineBuilder& b) {
            b.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor());
            b.addExtractor<StreamedVolumeComponent, StreamedVolumeItem>(streamedVolumeExtractor());
            b.addRenderer(std::make_unique<VolumeRenderer>(library));
            b.addRenderer(std::make_unique<StreamingVolumeRenderer>(bricks, std::make_shared<StreamingControl>()));
        };
    }

    Entity add(PickRig& rig, const std::function<void(VolumeComponent&)>& configure = {}, const Transform& t = {})
    {
        const Entity e = rig.scene.createEntity("volume");
        VolumeComponent v;
        v.volume = handle;
        if (configure)
            configure(v);
        rig.scene.addComponent<VolumeComponent>(e, v);
        rig.scene.setLocalTransform(e, t);
        return e;
    }
};

double surfaceZ(Point pixel)
{
    const auto [x, y] = PickRig::worldAt(pixel);
    return std::sqrt(kRadius * kRadius - x * x - y * y);
}

/// Position, patient position, voxel coordinates and values of a hit agree with each other and the data.
bool consistent(const PickHit& h, const ImageVolume& v, const Mat4& world = Mat4{})
{
    const auto* d = h.as<VolumePickDetail>();
    if (!d)
        return false;
    const Vec3 ijk = v.geometry().patientToVoxel(d->patientPosition);
    return close(transformPoint(world, d->patientPosition), h.position, 1e-4) && close(ijk, d->voxel, 1e-4) &&
           std::abs(ijk.x - d->index[0]) <= 0.501 && std::abs(ijk.y - d->index[1]) <= 0.501 &&
           std::abs(ijk.z - d->index[2]) <= 0.501 && d->storedValue == v.stored(d->index[0], d->index[1], d->index[2]) &&
           d->value == v.value(d->index[0], d->index[1], d->index[2]);
}

} // namespace

class TstVolumePicking final : public QObject {
    Q_OBJECT
private slots:
    void dvrPoliciesPickTheExpectedSample()
    {
        Volumes vol;
        MVX_RIG_OR_SKIP(rig, vol.setup());
        const Entity e = vol.add(rig);
        const Point pixel = PickRig::pixelAt(6, 4);
        for (auto policy : {VolumePickPolicy::Auto, VolumePickPolicy::FirstVisible, VolumePickPolicy::OpacityThreshold,
                            VolumePickPolicy::IntensityThreshold}) {
            PickOptions o = rig.options(pixel);
            o.query.volume.policy = policy;
            const auto hits = rig.pick(o);
            QCOMPARE(hits.size(), std::size_t(1));
            const PickHit& h = hits[0];
            QCOMPARE(h.entity, e);
            QCOMPARE(h.surface, PickSurface::Volume);
            QVERIFY2(std::abs(h.position.z - surfaceZ(pixel)) < 2.5, qPrintable(QString::number(h.position.z)));
            QVERIFY(std::abs(h.distance - (500.0 - h.position.z)) < 1.0);
            QVERIFY(consistent(h, *vol.sphere));
            QCOMPARE(h.as<VolumePickDetail>()->volume, vol.handle);
            QVERIFY(h.hasNormal);
            const double outward = dot(h.normal, normalized(h.position)); // the phantom is binary: voxel stair steps
            QVERIFY2(outward > 0.75, qPrintable(QString("policy %1 dot %2 at %3 %4 %5").arg(int(policy)).arg(outward).arg(h.position.x).arg(h.position.y).arg(h.position.z)));
        }
        // nothing outside the sphere is visible through this transfer function
        QVERIFY(rig.pick(PickRig::pixelAt(45, 0)).empty());
        // a threshold above every value finds nothing
        PickOptions o = rig.options(pixel);
        o.query.volume.policy = VolumePickPolicy::IntensityThreshold;
        o.query.volume.intensityThreshold = 2000;
        QVERIFY(rig.pick(o).empty());
        MVX_VERIFY_CLEAN(rig);
    }

    void mipReportsTheMaximum()
    {
        Volumes vol;
        MVX_RIG_OR_SKIP(rig, vol.setup());
        vol.add(rig, [](VolumeComponent& v) { v.mode = VolumeRenderMode::Mip; });
        const auto hits = rig.pick(PickRig::pixelAt(0, 0));
        QCOMPARE(hits.size(), std::size_t(1));
        const auto* d = hits[0].as<VolumePickDetail>();
        QVERIFY(d);
        QCOMPARE(d->policy, VolumePickPolicy::MaxIntensity);
        QCOMPARE(d->value, 1000.0);
        QVERIFY(!hits[0].hasNormal);
        QVERIFY(consistent(hits[0], *vol.sphere));
        MVX_VERIFY_CLEAN(rig);
    }

    void axialObliqueAndRotatedSlices()
    {
        Volumes vol;
        MVX_RIG_OR_SKIP(rig, vol.setup());
        const Point pixel = PickRig::pixelAt(10, -6);
        const auto [x, y] = PickRig::worldAt(pixel);
        auto pickSlice = [&](const SlicePlane& plane, const Transform& t = {}) {
            const Entity e = vol.add(rig, [&](VolumeComponent& v) {
                v.mode = VolumeRenderMode::Slice;
                v.slice = plane;
            }, t);
            auto hits = rig.pick(pixel);
            (void)rig.scene.destroyEntity(e);
            return hits;
        };

        auto axial = pickSlice({{0, 0, 9}, {0, 0, 1}});
        QCOMPARE(axial.size(), std::size_t(1));
        QCOMPARE(axial[0].surface, PickSurface::VolumeSlice);
        QVERIFY(close(axial[0].position, {x, y, 9}));
        QVERIFY(close(axial[0].normal, {0, 0, 1}));
        QVERIFY(consistent(axial[0], *vol.sphere));
        QCOMPARE(axial[0].as<VolumePickDetail>()->value, 1000.0);

        auto oblique = pickSlice({{0, 0, 0}, normalized(Vec3{1, 0, 1})});
        QCOMPARE(oblique.size(), std::size_t(1));
        QVERIFY(close(oblique[0].position, {x, y, -x}));
        QVERIFY(consistent(oblique[0], *vol.sphere));

        // sagittal and coronal slices of a volume turned to face the camera (patient axes != world axes)
        const Transform aboutY{{0, 0, 0}, quatFromAxisAngle({0, 1, 0}, kPi / 2), {1, 1, 1}};
        auto sagittal = pickSlice({{3, 0, 0}, {1, 0, 0}}, aboutY);
        QCOMPARE(sagittal.size(), std::size_t(1));
        QVERIFY(std::abs(sagittal[0].as<VolumePickDetail>()->patientPosition.x - 3) < 1e-3);
        QVERIFY(consistent(sagittal[0], *vol.sphere, aboutY.toMatrix()));
        const Transform aboutX{{0, 0, 0}, quatFromAxisAngle({1, 0, 0}, kPi / 2), {1, 1, 1}};
        auto coronal = pickSlice({{0, -5, 0}, {0, 1, 0}}, aboutX);
        QCOMPARE(coronal.size(), std::size_t(1));
        QVERIFY(std::abs(coronal[0].as<VolumePickDetail>()->patientPosition.y + 5) < 1e-3);
        QVERIFY(consistent(coronal[0], *vol.sphere, aboutX.toMatrix()));
        MVX_VERIFY_CLEAN(rig);
    }

    void nonUniformlyScaledAndTranslatedVolume()
    {
        Volumes vol;
        MVX_RIG_OR_SKIP(rig, vol.setup());
        const Transform t{{5, -3, 20}, {}, {1.5, 1.0, 0.5}};
        vol.add(rig, {}, t);
        const auto hits = rig.pick(PickRig::pixelAt(5, -3));
        QCOMPARE(hits.size(), std::size_t(1));
        QVERIFY(std::abs(hits[0].position.z - (20 + 0.5 * kRadius)) < 1.5);
        QVERIFY(consistent(hits[0], *vol.sphere, t.toMatrix()));
        QVERIFY(hits[0].normal.z > 0.95);
        MVX_VERIFY_CLEAN(rig);
    }

    void orderedWithMeshesAndFilteredByTargetsAndLayers()
    {
        Volumes vol;
        MVX_RIG_OR_SKIP(rig, vol.setup());
        const Entity volume = vol.add(rig);
        const Entity front = rig.addMesh(quad(10), Transform::fromTranslation({0, 0, 40}));
        const Entity behind = rig.addMesh(quad(10), Transform::fromTranslation({0, 0, -40}));
        const auto hits = rig.pick(Point(100, 100), 8);
        QCOMPARE(hits.size(), std::size_t(3));
        QCOMPARE(hits[0].entity, front);
        QCOMPARE(hits[1].entity, volume);
        QCOMPARE(hits[2].entity, behind);
        // the existing single-surface API keeps picking geometry only
        QVERIFY(rig.scene.destroyEntity(front));
        PickOptions legacy;
        legacy.viewport = Size(kViewSize, kViewSize);
        legacy.pixel = Point(100, 100);
        auto old = rig.engine->pickPoint(rig.engine->extract(rig.scene), rig.camera, legacy);
        QVERIFY(old && old.value());
        QCOMPARE(old.value()->entity, behind);
        QCOMPARE(rig.pick(rig.options(Point(100, 100), 8, PickTargets::Volumes)).size(), std::size_t(1));
        // a volume outside the view's layers is not drawn, so not picked
        rig.scene.addComponent<RenderLayerComponent>(volume, RenderLayerComponent{2u});
        PickOptions o = rig.options(Point(100, 100), 8, PickTargets::Volumes);
        o.layerMask = 1u;
        QVERIFY(rig.pick(o).empty());
        MVX_VERIFY_CLEAN(rig);
    }

    void streamedVolumesPickTheResidentBricks()
    {
        Volumes vol;
        MVX_RIG_OR_SKIP(rig, vol.setup());
        const BrickedVolumeHandle handle =
            vol.bricks->add(ImageVolumeBrickSource::create(vol.sphere, 16).value()).value();
        const Entity e = rig.scene.createEntity("streamed");
        StreamedVolumeComponent v;
        v.volume = handle;
        rig.scene.addComponent<StreamedVolumeComponent>(e, v);
        const Point pixel = PickRig::pixelAt(6, 4);
        QVERIFY(rig.pick(pixel).empty()); // nothing is on screen yet

        auto target = OffscreenTarget::create(rig.engine->graphics(), Size(kViewSize, kViewSize)).value();
        bool settled = false;
        for (int f = 0; f < 3000 && !settled; ++f) {
            auto r = rig.engine->render(rig.scene, rig.camera, RenderTargetInfo::fromOffscreen(*target));
            QVERIFY(r);
            settled = !r.value().redrawRequested;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        QVERIFY(settled);
        const auto hits = rig.pick(pixel);
        QCOMPARE(hits.size(), std::size_t(1));
        const PickHit& h = hits[0];
        QCOMPARE(h.entity, e);
        QVERIFY2(std::abs(h.position.z - surfaceZ(pixel)) < 2.5, qPrintable(QString::number(h.position.z)));
        const auto* d = h.as<VolumePickDetail>();
        QVERIFY(d);
        QCOMPARE(d->brickedVolume, handle);
        QCOMPARE(d->resolutionLevel, 0);
        QCOMPARE(d->value, vol.sphere->value(d->index[0], d->index[1], d->index[2]));
        MVX_VERIFY_CLEAN(rig);
    }
};

QTEST_GUILESS_MAIN(TstVolumePicking)
#include "tst_volume_picking.moc"
