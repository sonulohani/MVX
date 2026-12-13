// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Synchronized MPR views and line overlays (GPU, skipped without a Vulkan device).

#include <QtTest>

#include <GpuTestSupport.hpp>

#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/imaging/Phantom.hpp>
#include <mvx/volume/LineOverlay.hpp>
#include <mvx/volume/MprViews.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

using namespace mvx;

namespace {

constexpr int kSize = 128;

struct Rig {
    std::shared_ptr<VolumeLibrary> library = std::make_shared<VolumeLibrary>();
    std::unique_ptr<Engine> engine;
    std::unique_ptr<OffscreenTarget> target;
    Scene scene;
    std::shared_ptr<const ImageVolume> volume;
    VolumeHandle handle;
    Entity placement;
    std::optional<MprViewSet> set;
};

bool setup(Rig& rig)
{
    EngineConfig cfg;
    cfg.graphics = test::testGraphicsConfig();
    EngineBuilder builder;
    builder.setConfig(cfg).setLogger(test::testLog().logger());
    builder.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor());
    builder.addRenderer(std::make_unique<VolumeRenderer>(rig.library));
    builder.addExtractor<LineOverlayComponent, LineOverlayItem>(lineOverlayExtractor());
    builder.addRenderer(std::make_unique<LineOverlayRenderer>());
    auto e = builder.build();
    if (!e)
        return false;
    rig.engine = std::move(e).value();
    auto t = OffscreenTarget::create(rig.engine->graphics(), Size(kSize, kSize), rhi::Texture::RGBA8);
    if (!t)
        return false;
    rig.target = std::move(t).value();

    auto vol = makeCtPhantom(64, 2.0);
    if (!vol)
        return false;
    rig.volume = vol.value();
    auto h = rig.library->add(rig.volume);
    if (!h)
        return false;
    rig.handle = h.value();
    rig.placement = rig.scene.createEntity("Patient");
    auto set = MprViewSet::create(rig.scene, rig.placement, rig.handle, rig.volume);
    if (!set)
        return false;
    rig.set = std::move(set).value();
    return true;
}

Image renderView(Rig& rig, MprAxis axis, std::uint32_t mask, bool* ok = nullptr)
{
    Image out;
    RenderOptions opts;
    opts.layerMask = mask;
    opts.readback = [&](Image img) { out = std::move(img); };
    auto r = rig.engine->render(rig.scene, rig.set->view(axis).camera, RenderTargetInfo::fromOffscreen(*rig.target), opts);
    if (ok)
        *ok = r.ok();
    return out;
}

bool isBackground(const test::Color& c)
{
    return std::abs(c.redF() - 0.08) < 0.02 && std::abs(c.greenF() - 0.09) < 0.02 && std::abs(c.blueF() - 0.11) < 0.02;
}

test::Color pixelAt(const Image& img, const std::array<double, 2>& p)
{
    return test::pixelColor(img, static_cast<int>(std::lround(p[0])), static_cast<int>(std::lround(p[1])));
}

} // namespace

class TstMpr : public QObject {
    Q_OBJECT
private slots:
    void crosshairIsClampedAndScrollMovesAlongTheNormal()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setup(rig));
        auto& s = *rig.set;
        s.setCrosshair({1000, 1000, 1000});
        const Vec3 c = s.crosshair();
        QVERIFY(c.x < 70 && c.y < 70 && c.z < 70 && c.x > 0);  // inside the 128 mm box
        s.setCrosshair({0, 0, 0});
        s.scroll(MprAxis::Axial, 10);
        QVERIFY(std::abs(s.crosshair().z - 10) < 1e-9);
        QVERIFY(std::abs(s.crosshair().x) < 1e-9);
        s.scroll(MprAxis::Sagittal, 5);
        QVERIFY(std::abs(std::abs(s.crosshair().x) - 5) < 1e-9);
    }

    void pixelMappingRoundTripsAndFollowsRadiologicalConvention()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setup(rig));
        auto& s = *rig.set;
        for (MprAxis a : {MprAxis::Axial, MprAxis::Coronal, MprAxis::Sagittal}) {
            const Vec3 p = s.patientFromPixel(a, 30, 90, kSize, kSize);
            const auto px = s.pixelFromPatient(a, p, kSize, kSize);
            QVERIFY(std::abs(px[0] - 30) < 1e-6 && std::abs(px[1] - 90) < 1e-6);
        }
        // axial: patient left (+x in LPS) on the image right, anterior (-y) up
        const auto left = s.pixelFromPatient(MprAxis::Axial, {20, 0, 0}, kSize, kSize);
        QVERIFY(left[0] > kSize / 2.0);
        const auto ant = s.pixelFromPatient(MprAxis::Axial, {0, -20, 0}, kSize, kSize);
        QVERIFY(ant[1] < kSize / 2.0);
        // coronal: superior up; sagittal: superior up
        QVERIFY(s.pixelFromPatient(MprAxis::Coronal, {0, 0, 20}, kSize, kSize)[1] < kSize / 2.0);
        QVERIFY(s.pixelFromPatient(MprAxis::Sagittal, {0, 0, 20}, kSize, kSize)[1] < kSize / 2.0);
        // clicking a pixel moves the crosshair there
        s.setCrosshairFromPixel(MprAxis::Axial, 80, 40, kSize, kSize);
        const Vec3 want = s.patientFromPixel(MprAxis::Axial, 80, 40, kSize, kSize);
        QVERIFY(length(s.crosshair() - Vec3{want.x, want.y, 0}) < 1e-6);
    }

    void threeViewsRenderOwnLayerWithCrosshair()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setup(rig));
        auto& s = *rig.set;
        s.setCrosshair({0, 0, 0});

        bool ok = false;
        // bone sphere (patient x = +19) is bright, and on the right half of the image
        s.setCrosshairVisible(false);
        const Image plainAxial = renderView(rig, MprAxis::Axial, s.view(MprAxis::Axial).layerMask, &ok);
        QVERIFY(ok);
        const auto bone = s.pixelFromPatient(MprAxis::Axial, {19, 0, 0}, kSize, kSize);
        QVERIFY(bone[0] > kSize / 2.0);
        QVERIFY(pixelAt(plainAxial, bone).red() > 200);
        QVERIFY(isBackground(test::pixelColor(plainAxial, 1, 1)));
        s.setCrosshairVisible(true);
        const Image axial = renderView(rig, MprAxis::Axial, s.view(MprAxis::Axial).layerMask, &ok);
        QVERIFY(ok);

        // crosshair: a point on the horizontal (coronal-plane) line, away from the centre, is green
        const auto onLine = s.pixelFromPatient(MprAxis::Axial, {30, 0, 0}, kSize, kSize);
        const test::Color c = pixelAt(axial, onLine);
        QVERIFY2(c.green() > c.red() + 30 && c.green() > c.blue() + 30, qPrintable(c.name()));

        // a view only draws entities of its own layer
        const Image empty = renderView(rig, MprAxis::Axial, 1u);
        QVERIFY(isBackground(test::pixelColor(empty, 64, 64)));
        const Image coronalLayer = renderView(rig, MprAxis::Axial, s.view(MprAxis::Coronal).layerMask);
        QVERIFY(!isBackground(test::pixelColor(coronalLayer, 64, 64)));  // shows the coronal slice from the axial camera edge-on: nothing in-plane is not required
        for (MprAxis a : {MprAxis::Coronal, MprAxis::Sagittal}) {
            const Image img = renderView(rig, a, s.view(a).layerMask, &ok);
            QVERIFY(ok);
            QVERIFY(!isBackground(test::pixelColor(img, 64, 64)));
        }

        s.setCrosshairVisible(false);
        const Image plain = renderView(rig, MprAxis::Axial, s.view(MprAxis::Axial).layerMask);
        const test::Color p = pixelAt(plain, onLine);
        QVERIFY(!(p.green() > p.red() + 30 && p.green() > p.blue() + 30));
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void scrollingChangesTheSlice()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setup(rig));
        auto& s = *rig.set;
        s.setCrosshairVisible(false);
        s.setCrosshair({0, 0, 0});
        const Image a = renderView(rig, MprAxis::Axial, s.view(MprAxis::Axial).layerMask);
        s.scroll(MprAxis::Axial, 40);  // above the spheres
        const Image b = renderView(rig, MprAxis::Axial, s.view(MprAxis::Axial).layerMask);
        QVERIFY(!test::sameImage(a, b));
        const auto bone = s.pixelFromPatient(MprAxis::Axial, {19, 0, 0}, kSize, kSize);
        QVERIFY(pixelAt(a, bone).red() > 240);
        QVERIFY(pixelAt(b, bone).red() < 200);
    }
};

QTEST_GUILESS_MAIN(TstMpr)
#include "tst_mpr.moc"
