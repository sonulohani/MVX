// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Streamed volume rendering on a real Vulkan device (skipped without one): the image must match the
// whole-volume renderer once the bricks have arrived, and must still work with a cache far too small for the
// volume.

#include <QtTest>

#include <chrono>
#include <thread>

#include <GpuTestSupport.hpp>

#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/imaging/Phantom.hpp>
#include <mvx/rendering/MeshRenderer.hpp>
#include <mvx/volume/StreamingVolumeRenderer.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

using namespace mvx;

namespace {

constexpr int kBrick = 16;

struct Rig {
    std::shared_ptr<VolumeLibrary> whole = std::make_shared<VolumeLibrary>();
    std::shared_ptr<BrickedVolumeLibrary> bricks = std::make_shared<BrickedVolumeLibrary>();
    std::shared_ptr<StreamingControl> control = std::make_shared<StreamingControl>();
    std::unique_ptr<Engine> engine;
    std::unique_ptr<OffscreenTarget> target;
    StreamingVolumeRenderer* renderer = nullptr;
    Scene scene;
    Entity camera, entity;
    VolumeHandle wholeHandle;
    BrickedVolumeHandle brickHandle;
    std::shared_ptr<const ImageVolume> volume;
};

/// Same orthographic camera as tst_volume: 160 mm tall in 128 px, looking down -Z from z = 300.
bool setupRig(Rig& rig, int brickSize = kBrick)
{
    EngineConfig cfg;
    cfg.graphics = test::testGraphicsConfig();
    EngineBuilder builder;
    builder.setConfig(cfg).setLogger(test::testLog().logger());
    builder.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor())
        .addExtractor<StreamedVolumeComponent, StreamedVolumeItem>(streamedVolumeExtractor());
    builder.addRenderer<MeshRenderer>();
    builder.addRenderer(std::make_unique<VolumeRenderer>(rig.whole));
    auto streaming = std::make_unique<StreamingVolumeRenderer>(rig.bricks, rig.control);
    rig.renderer = streaming.get();
    builder.addRenderer(std::move(streaming));
    auto e = builder.build();
    if (!e) {
        qWarning() << QString::fromStdString(e.error().message);
        return false;
    }
    rig.engine = std::move(e).value();
    auto t = OffscreenTarget::create(rig.engine->graphics(), Size(128, 128), rhi::Texture::RGBA8, 1);
    if (!t)
        return false;
    rig.target = std::move(t).value();

    rig.camera = rig.scene.createEntity("Camera");
    CameraComponent cam;
    cam.projection = CameraComponent::Projection::Orthographic;
    cam.orthoHeight = 160.0;
    cam.nearPlane = 1.0;
    cam.farPlane = 1000.0;
    rig.scene.addComponent<CameraComponent>(rig.camera, cam);
    rig.scene.setLocalTransform(rig.camera, Transform::fromTranslation({0, 0, 300}));

    auto vol = makeCtPhantom(64, 2.0);
    if (!vol)
        return false;
    rig.volume = vol.value();
    rig.wholeHandle = rig.whole->add(rig.volume).value();
    auto src = ImageVolumeBrickSource::create(rig.volume, brickSize);
    if (!src)
        return false;
    rig.brickHandle = rig.bricks->add(src.value()).value();
    return true;
}

struct Look {
    VolumeRenderMode mode = VolumeRenderMode::Dvr;
    WindowLevel window = WindowLevel::bone();
    TransferFunction tf = TransferFunction::grayscale();
    bool shaded = false;
    SlicePlane slice;
};

void showWhole(Rig& rig, const Look& l)
{
    if (rig.entity.id)
        (void)rig.scene.destroyEntity(rig.entity);
    rig.entity = rig.scene.createEntity("Whole");
    VolumeComponent vc;
    vc.volume = rig.wholeHandle;
    vc.mode = l.mode;
    vc.window = l.window;
    vc.transferFunction = l.tf;
    vc.shaded = l.shaded;
    vc.slice = l.slice;
    rig.scene.addComponent<VolumeComponent>(rig.entity, vc);
}

void showStreamed(Rig& rig, const Look& l)
{
    if (rig.entity.id)
        (void)rig.scene.destroyEntity(rig.entity);
    rig.entity = rig.scene.createEntity("Streamed");
    StreamedVolumeComponent vc;
    vc.volume = rig.brickHandle;
    vc.mode = l.mode;
    vc.window = l.window;
    vc.transferFunction = l.tf;
    vc.shaded = l.shaded;
    vc.slice = l.slice;
    rig.scene.addComponent<StreamedVolumeComponent>(rig.entity, vc);
}

/// Renders frames until the renderer stops asking for more (bounded); returns the last image.
bool renderSettled(Rig& rig, Image& out, int* frames = nullptr)
{
    for (int f = 0; f < 3000; ++f) {
        RenderOptions opts;
        opts.readback = [&](Image img) { out = std::move(img); };
        auto r = rig.engine->render(rig.scene, rig.camera, RenderTargetInfo::fromOffscreen(*rig.target), opts);
        if (!r) {
            qWarning() << QString::fromStdString(r.error().message);
            return false;
        }
        if (frames)
            *frames = f + 1;
        if (!r.value().redrawRequested)
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

Image renderOnce(Rig& rig)
{
    Image img;
    RenderOptions opts;
    opts.readback = [&](Image i) { img = std::move(i); };
    auto r = rig.engine->render(rig.scene, rig.camera, RenderTargetInfo::fromOffscreen(*rig.target), opts);
    return r ? img : Image();
}

/// Mean absolute per-channel difference (0..255) of two equally sized images.
double meanDifference(const Image& a, const Image& b)
{
    const Image& x = a;
    const Image& y = b;
    if (x.size() != y.size())
        return 1e9;
    double sum = 0;
    for (int j = 0; j < x.height; ++j)
        for (int i = 0; i < x.width; ++i) {
            const std::uint32_t p = x.pixel(i, j), q = y.pixel(i, j);
            sum += std::abs(int((p >> 16) & 0xff) - int((q >> 16) & 0xff)) + std::abs(int((p >> 8) & 0xff) - int((q >> 8) & 0xff)) + std::abs(int(p & 0xff) - int(q & 0xff));
        }
    return sum / (3.0 * x.width * x.height);
}

bool isBackground(const test::Color& c)
{
    return std::abs(c.redF() - 0.08) < 0.02 && std::abs(c.greenF() - 0.09) < 0.02 && std::abs(c.blueF() - 0.11) < 0.02;
}

} // namespace

class TstStreaming : public QObject {
    Q_OBJECT
private slots:
    void dvrMatchesTheWholeVolumeRenderer()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        Look look;
        look.shaded = true;
        showWhole(rig, look);
        const Image whole = renderOnce(rig);
        showStreamed(rig, look);
        Image streamed;
        QVERIFY(renderSettled(rig, streamed));
        QVERIFY(!streamed.isNull());
        const double diff = meanDifference(whole, streamed);
        QVERIFY2(diff < 2.0, qPrintable(QStringLiteral("mean difference %1").arg(diff)));
        const auto st = rig.control->stats();
        QVERIFY(st.active);
        QVERIFY(st.streamer.settled);
        QCOMPARE(st.levels, 3);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void mipAndSlicesMatchToo()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        const auto geometry = rig.volume->geometry();

        Look mip;
        mip.mode = VolumeRenderMode::Mip;
        mip.tf = TransferFunction::opaqueGrayscale();
        Look axial;
        axial.mode = VolumeRenderMode::Slice;
        axial.window = WindowLevel::softTissue();
        axial.tf = TransferFunction::opaqueGrayscale();
        axial.slice = SlicePlane::alongVoxelAxis(geometry, 2, 0.5);
        Look coronalOffCentre = axial;
        coronalOffCentre.slice = SlicePlane::alongVoxelAxis(geometry, 2, 0.3);

        for (const Look& l : {mip, axial, coronalOffCentre}) {
            showWhole(rig, l);
            const Image whole = renderOnce(rig);
            showStreamed(rig, l);
            Image streamed;
            QVERIFY(renderSettled(rig, streamed));
            const double diff = meanDifference(whole, streamed);
            QVERIFY2(diff < 2.0, qPrintable(QStringLiteral("mode %1: mean difference %2").arg(int(l.mode)).arg(diff)));
        }
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    // Opaque and translucent meshes composite with a streamed volume exactly as with a whole one
    // (docs/unified_transparency.md): same pictures, and the covered pixels show the box.
    void meshesCompositeWithStreamedVolumesLikeWithWholeOnes()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        const auto addBox = [&](Vec3 size, Vec3 centre, Vec4f colour, float opacity) {
            auto mesh = rig.engine->meshLibrary()->add(primitives::makeBox(size));
            const Entity e = rig.scene.createEntity("box");
            rig.scene.addComponent<MeshComponent>(e, MeshComponent{mesh.value()});
            MaterialComponent m;
            m.shading = ShadingModel::Unlit;
            m.baseColor = colour;
            m.opacity = opacity;
            rig.scene.addComponent<MaterialComponent>(e, m);
            rig.scene.setLocalTransform(e, Transform::fromTranslation(centre));
        };
        addBox({20, 20, 20}, {19, 0, 40}, {0.1f, 0.2f, 0.9f, 1}, 1.0f);      // opaque, inside the volume (z 30..50), in front of the bone sphere at x = 19
        addBox({90, 90, 2}, {0, 0, 80}, {0.1f, 0.9f, 0.1f, 1}, 0.5f);        // translucent, in front of the volume
        Look look;
        look.window = WindowLevel::bone();
        // only dense material (bone) is visible
        look.tf = TransferFunction({{0.0, {1, 0, 0, 0}}, {0.5, {1, 0, 0, 0}}, {0.6, {1, 0.2f, 0, 1}}, {1.0, {1, 1, 0, 1}}});
        showWhole(rig, look);
        const Image whole = renderOnce(rig);
        showStreamed(rig, look);
        Image streamed;
        QVERIFY(renderSettled(rig, streamed));
        const double diff = meanDifference(whole, streamed);
        QVERIFY2(diff < 2.0, qPrintable(QStringLiteral("mean difference %1").arg(diff)));
        // the box hides the bone sphere behind it: blue seen through the green plate, nothing red from the volume
        const test::Color c = test::pixelColor(streamed, static_cast<int>(64 + 0.8 * 19), 64);
        QVERIFY2(c.blue() > c.red() + 40 && c.blue() > 100, qPrintable(c.name()));
        QVERIFY(test::pixelColor(streamed, static_cast<int>(64 + 0.8 * 19), static_cast<int>(64 + 0.8 * 13)).red() > 60); // just outside the box: the bone shows
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void aTinyCacheStillShowsTheVolume()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        // room for 8 bricks of 18^3 int16 voxels, while the volume has 64 of them at full resolution
        StreamingSettings s;
        s.cacheBytes = 8 * 18 * 18 * 18 * 2;
        rig.control->setSettings(s);

        Look look;
        look.tf = TransferFunction::opaqueGrayscale();
        look.mode = VolumeRenderMode::Mip;
        look.window = WindowLevel::softTissue(); // bone saturates, so a coarse average of it still does
        showWhole(rig, look);
        const Image whole = renderOnce(rig);
        showStreamed(rig, look);
        Image streamed;
        QVERIFY(renderSettled(rig, streamed));

        const auto st = rig.control->stats();
        QVERIFY(st.active);
        QVERIFY(st.streamer.slotCount <= 8);
        QVERIFY(st.streamer.slotsUsed <= 8);
        QVERIFY(st.streamer.effectiveLodBias > 1.0);        // the view was coarsened to fit
        QVERIFY(st.cacheBytes < st.fullBytes);
        QVERIFY(!isBackground(test::pixelColor(streamed, 64, 64))); // there is a volume on screen
        // coarse, but still the same picture: the bone sphere is the brightest thing on the left of centre
        QVERIFY(test::pixelColor(streamed, static_cast<int>(64 + 0.8 * 19), 64).red() > 200);
        const double diff = meanDifference(whole, streamed);
        QVERIFY2(diff < 25.0, qPrintable(QStringLiteral("mean difference %1").arg(diff)));
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void movingAroundWithATinyCacheEvictsAndStaysCorrect()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        StreamingSettings s;
        s.cacheBytes = 8 * 18 * 18 * 18 * 2; // 8 bricks
        rig.control->setSettings(s);

        Look look;
        look.mode = VolumeRenderMode::Mip;
        look.window = WindowLevel::softTissue();
        look.tf = TransferFunction::opaqueGrayscale();
        showStreamed(rig, look);

        // zoom to a 48 mm window and look at the bone sphere (x = +19), then at the opposite side, then back
        rig.scene.patchComponent<CameraComponent>(rig.camera, [](CameraComponent& c) { c.orthoHeight = 48.0; });
        auto lookAt = [&](double x) {
            rig.scene.setLocalTransform(rig.camera, Transform::fromTranslation({x, 0, 300}));
            Image img;
            return renderSettled(rig, img) ? img : Image();
        };
        // world x = 25 (inside the bone sphere) is at image column 64 + (25 - cameraX) / 48 * 128
        const auto boneColumn = [](double cameraX) { return static_cast<int>(64 + (25 - cameraX) / 48.0 * 128.0); };

        const Image first = lookAt(40);
        QVERIFY(!first.isNull());
        QVERIFY(test::pixelColor(first, boneColumn(40), 64).red() > 200);
        const Image away = lookAt(-40);
        QVERIFY(!away.isNull());
        QVERIFY(!isBackground(test::pixelColor(away, 64, 64)));
        const Image back = lookAt(40);
        QVERIFY(!back.isNull());
        QVERIFY(test::pixelColor(back, boneColumn(40), 64).red() > 200);
        QVERIFY(meanDifference(first, back) < 2.0); // evicted and streamed again: the same picture

        const auto st = rig.control->stats();
        QVERIFY2(st.streamer.evictions > 0, qPrintable(QString::number(st.streamer.evictions)));
        QVERIFY(st.streamer.slotsUsed <= 8);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void invisibleBricksAreNeverStreamed()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        Look bone;  // only bone (1000 HU) is opaque; the body and the air are transparent
        bone.tf = TransferFunction({{0.0, {0, 0, 0, 0}}, {0.6, {0, 0, 0, 0}}, {0.8, {1, 1, 1, 1}}, {1.0, {1, 1, 1, 1}}});
        showStreamed(rig, bone);
        Image img;
        QVERIFY(renderSettled(rig, img));
        const auto st = rig.control->stats();
        QVERIFY(st.streamer.bricksLoaded > 0);
        QVERIFY2(st.streamer.bricksLoaded < 30, qPrintable(QString::number(st.streamer.bricksLoaded)));
        QVERIFY(st.streamer.emptyLeaves > 0);
        QVERIFY(test::pixelColor(img, static_cast<int>(64 + 0.8 * 19), 64).red() > 100); // the bone is there
    }

    void settingsChangeRebuildsTheCache()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        Look look;
        showStreamed(rig, look);
        Image img;
        QVERIFY(renderSettled(rig, img));
        const auto big = rig.control->stats();
        StreamingSettings s = rig.control->settings();
        s.cacheBytes = 6 * 18 * 18 * 18 * 2;
        rig.control->setSettings(s);
        QVERIFY(renderSettled(rig, img));
        const auto small = rig.control->stats();
        QVERIFY(small.cacheBytes < big.cacheBytes);
        QVERIFY(small.streamer.slotCount < big.streamer.slotCount);
        QCOMPARE(rig.renderer->residentVolumes(), std::size_t(1));
    }

    void removingTheVolumeKeepsRenderingAlive()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        showStreamed(rig, Look{});
        Image img;
        QVERIFY(renderSettled(rig, img));
        QVERIFY(rig.bricks->remove(rig.brickHandle));
        const Image after = renderOnce(rig);
        QVERIFY(!after.isNull());
        QVERIFY(isBackground(test::pixelColor(after, 64, 64)));
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }
};

QTEST_GUILESS_MAIN(TstStreaming)
#include "tst_streaming.moc"
