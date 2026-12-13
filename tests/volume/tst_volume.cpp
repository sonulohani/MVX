// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// End-to-end volume rendering tests on a real Vulkan device (skipped without one).

#include <QtTest>

#include <GpuTestSupport.hpp>

#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/imaging/Phantom.hpp>
#include <mvx/rendering/MeshRenderer.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

using namespace mvx;

namespace {

struct Rig {
    std::shared_ptr<VolumeLibrary> library = std::make_shared<VolumeLibrary>();
    std::unique_ptr<Engine> engine;
    std::unique_ptr<OffscreenTarget> target;
    VolumeRenderer* renderer = nullptr;
    Scene scene;
    Entity camera, volumeEntity;
    VolumeHandle handle;
};

/// Orthographic camera (160 mm tall, 128 px => 0.8 px/mm) looking down -Z from z = 300; a 64^3 CT
/// phantom at 2 mm spacing at the origin. Image x = 64 + 0.8 * world x.
bool setupRig(Rig& rig, int samples = 1)
{
    EngineConfig cfg;
    cfg.graphics = test::testGraphicsConfig();
    EngineBuilder builder;
    builder.setConfig(cfg).setLogger(test::testLog().logger());
    builder.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor());
    auto renderer = std::make_unique<VolumeRenderer>(rig.library);
    rig.renderer = renderer.get();
    builder.addRenderer(std::move(renderer));
    auto e = builder.build();
    if (!e) {
        qWarning() << QString::fromStdString(e.error().message);
        return false;
    }
    rig.engine = std::move(e).value();
    auto t = OffscreenTarget::create(rig.engine->graphics(), Size(128, 128), rhi::Texture::RGBA8, samples);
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
    auto h = rig.library->add(vol.value());
    if (!h)
        return false;
    rig.handle = h.value();
    rig.volumeEntity = rig.scene.createEntity("Volume");
    VolumeComponent vc;
    vc.volume = rig.handle;
    rig.scene.addComponent<VolumeComponent>(rig.volumeEntity, vc);
    return true;
}

void configure(Rig& rig, const std::function<void(VolumeComponent&)>& fn)
{
    rig.scene.patchComponent<VolumeComponent>(rig.volumeEntity, fn);
}

Result<FrameStats> renderTo(Rig& rig, Image& out)
{
    RenderOptions opts;
    opts.readback = [&](Image img) { out = std::move(img); };
    return rig.engine->render(rig.scene, rig.camera, RenderTargetInfo::fromOffscreen(*rig.target), opts);
}

int gray(const Image& img, double xMm, double yMm = 0.0)
{
    return test::pixelColor(img, static_cast<int>(64 + 0.8 * xMm), static_cast<int>(64 - 0.8 * yMm)).red();
}

bool isBackground(const test::Color& c)
{
    return std::abs(c.redF() - 0.08) < 0.02 && std::abs(c.greenF() - 0.09) < 0.02 && std::abs(c.blueF() - 0.11) < 0.02;
}

} // namespace

class TstVolume : public QObject {
    Q_OBJECT
private slots:
    void mipShowsTheBrightestValueAlongEachRay()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        configure(rig, [](VolumeComponent& v) {
            v.mode = VolumeRenderMode::Mip;
            v.transferFunction = TransferFunction::opaqueGrayscale();
        });
        Image img;
        auto stats = renderTo(rig, img);
        QVERIFY2(stats.ok(), stats.ok() ? "" : stats.error().message.c_str());
        QCOMPARE(stats.value().drawCalls, 1u);
        QVERIFY(gray(img, 19) > 250);                      // bone sphere: above the window
        QVERIFY(std::abs(gray(img, -19) - 128) < 8);       // cavity ray still crosses tissue: 40 HU -> 0.5
        QVERIFY(std::abs(gray(img, 0) - 128) < 8);
        QVERIFY(isBackground(test::pixelColor(img, 2, 2)));       // outside the box
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void axialAndCoronalSlicesSampleTheRightPlane()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        const auto geometry = rig.library->volume(rig.handle)->geometry();
        configure(rig, [&](VolumeComponent& v) {
            v.mode = VolumeRenderMode::Slice;
            v.transferFunction = TransferFunction::opaqueGrayscale();
            v.slice = SlicePlane::alongVoxelAxis(geometry, 2, 0.5); // z = 0 (axial)
        });
        Image axial;
        QVERIFY(renderTo(rig, axial).ok());
        QVERIFY(gray(axial, 19) > 250);          // bone
        QVERIFY(gray(axial, -19) < 5);           // lung cavity (-700 HU) is below the window
        QVERIFY(std::abs(gray(axial, 0) - 128) < 8);

        // moving the plane out of the bone sphere (radius 16 mm around x = 19) hides it
        configure(rig, [&](VolumeComponent& v) { v.slice.point = {0, 0, 40}; });
        Image off;
        QVERIFY(renderTo(rig, off).ok());
        QVERIFY(gray(off, 19) < 140 && gray(off, 19) > 110); // tissue only

        // window/level changes the mapping: bone window makes tissue (40 HU) darker
        configure(rig, [&](VolumeComponent& v) {
            v.slice.point = {0, 0, 0};
            v.window = WindowLevel::bone();
        });
        Image bone;
        QVERIFY(renderTo(rig, bone).ok());
        QVERIFY(std::abs(gray(bone, 0) - 69) < 8); // (40 + 500) / 2000 = 0.27

        // a coronal slice (y = 0) seen from above: image x is world x, image up is -z
        rig.scene.setLocalTransform(rig.camera, Transform{{0, 300, 0}, quatFromAxisAngle({1, 0, 0}, radians(-90.0)), {1, 1, 1}});
        configure(rig, [&](VolumeComponent& v) {
            v.window = WindowLevel::softTissue();
            v.slice = SlicePlane::alongVoxelAxis(geometry, 1, 0.5);
        });
        Image coronal;
        QVERIFY(renderTo(rig, coronal).ok());
        QVERIFY(gray(coronal, 19) > 250);
        QVERIFY(gray(coronal, -19) < 5);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void entityTransformPlacesTheVolume()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        configure(rig, [](VolumeComponent& v) {
            v.mode = VolumeRenderMode::Mip;
            v.transferFunction = TransferFunction::opaqueGrayscale();
        });
        // the entity's world transform maps patient space to world: shift by +30 mm in x
        rig.scene.setLocalTransform(rig.volumeEntity, Transform::fromTranslation({30, 0, 0}));
        Image img;
        QVERIFY(renderTo(rig, img).ok());
        QVERIFY(gray(img, 30 + 19) > 250);                // the bone sphere moved with it
        QVERIFY(gray(img, 19) < 200);                     // and left its old place (tissue 128)
        QVERIFY(isBackground(test::pixelColor(img, static_cast<int>(64 - 0.8 * 40), 64)));   // left of the shifted box (-34 mm)
        QVERIFY(!isBackground(test::pixelColor(img, static_cast<int>(64 - 0.8 * 25), 64))); // inside it
    }

    void dvrAccumulatesOpacityAndRespectsTheTransferFunction()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        configure(rig, [](VolumeComponent& v) {
            v.mode = VolumeRenderMode::Dvr;
            v.window = WindowLevel::bone(); // -500 .. 1500
            // only dense material (bone) is visible
            v.transferFunction = TransferFunction({{0.0, {1, 0, 0, 0}}, {0.5, {1, 0, 0, 0}}, {0.6, {1, 0.2f, 0, 1}}, {1.0, {1, 1, 0, 1}}});
        });
        Image img;
        QVERIFY(renderTo(rig, img).ok());
        const test::Color boneColor = test::pixelColor(img, static_cast<int>(64 + 0.8 * 19), 64);
        QVERIFY2(boneColor.red() > 200 && boneColor.blue() < 40, qPrintable(boneColor.name()));
        QVERIFY(isBackground(test::pixelColor(img, static_cast<int>(64 - 0.8 * 19), 64))); // tissue and cavity are transparent
        QVERIFY(isBackground(test::pixelColor(img, 64, 64)));

        // shading and a lower opacity scale stay valid and change the image
        configure(rig, [](VolumeComponent& v) {
            v.shaded = true;
            v.opacityScale = 0.3f;
        });
        Image shaded;
        QVERIFY(renderTo(rig, shaded).ok());
        QVERIFY(!test::sameImage(shaded, img));
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void gpuTextureIsUploadedOncePerRevisionAndStaleHandlesDrawNothing()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        configure(rig, [](VolumeComponent& v) { v.mode = VolumeRenderMode::Mip; });
        Image img;
        for (int i = 0; i < 3; ++i)
            QVERIFY(renderTo(rig, img).ok());
        QCOMPARE(rig.renderer->textureUploads(), 1ull);
        QCOMPARE(rig.renderer->residentVolumes(), std::size_t(1));

        auto next = makeSpherePhantom({16, 16, 16}, {4, 4, 4}, 20.0, 800, -1000);
        QVERIFY(next.ok());
        QVERIFY(rig.library->update(rig.handle, next.value()).ok());
        QVERIFY(renderTo(rig, img).ok());
        QCOMPARE(rig.renderer->textureUploads(), 2ull);

        QVERIFY(rig.library->remove(rig.handle));
        auto stats = renderTo(rig, img);
        QVERIFY(stats.ok());
        QCOMPARE(stats.value().drawCalls, 0u);
        QVERIFY(isBackground(test::pixelColor(img, 64, 64)));
    }

    void volumesOverTheLimitAreDownsampledAndStillPlacedCorrectly()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        rig.renderer->setMaxTextureDimension(32); // the 64^3 phantom needs a 2x reduction
        configure(rig, [](VolumeComponent& v) {
            v.mode = VolumeRenderMode::Mip;
            v.transferFunction = TransferFunction::opaqueGrayscale();
        });
        Image img;
        auto stats = renderTo(rig, img);
        QVERIFY2(stats.ok(), stats.ok() ? "" : stats.error().message.c_str());
        QCOMPARE(rig.renderer->downsampleFactor(rig.handle), 2);
        QCOMPARE(rig.renderer->downsampleFactor(VolumeHandle{}), 0);
        // same picture as the full-resolution case: bone sphere bright, cavity ray still tissue, box in place
        QVERIFY(gray(img, 19) > 240);
        QVERIFY(std::abs(gray(img, -19) - 128) < 12);
        QVERIFY(isBackground(test::pixelColor(img, 2, 2)));
        QVERIFY(!isBackground(test::pixelColor(img, 64 + 50, 64)));   // inside the 128 mm box (+-51 px)
        QVERIFY(isBackground(test::pixelColor(img, 64 + 56, 64)));    // outside it
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void byteLimitAlsoDownsamples()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        const auto bytes = rig.library->volume(rig.handle)->byteSize();
        rig.renderer->setMaxTextureBytes(bytes / 4); // forces at least 2x (8x fewer voxels)
        Image img;
        QVERIFY(renderTo(rig, img).ok());
        QVERIFY(rig.renderer->downsampleFactor(rig.handle) >= 2);
    }

    void cameraInsideTheVolumeStillRenders()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig));
        configure(rig, [](VolumeComponent& v) {
            v.mode = VolumeRenderMode::Mip;
            v.transferFunction = TransferFunction::opaqueGrayscale();
        });
        rig.scene.setLocalTransform(rig.camera, Transform::fromTranslation({0, 0, 10})); // inside the 128 mm box
        Image img;
        QVERIFY(renderTo(rig, img).ok());
        QVERIFY(std::abs(test::pixelColor(img, 64, 64).red() - 128) < 10); // tissue ahead of the eye
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void multisampledTargetsWork()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        const bool has4 = test::supportsSamples(probe->rhi(), 4);
        probe.reset();
        if (!has4)
            QSKIP("4x MSAA is not supported by this device");
        Rig rig;
        QVERIFY(setupRig(rig, 4));
        configure(rig, [](VolumeComponent& v) {
            v.mode = VolumeRenderMode::Mip;
            v.transferFunction = TransferFunction::opaqueGrayscale();
        });
        Image img;
        auto stats = renderTo(rig, img);
        QVERIFY2(stats.ok(), stats.ok() ? "" : stats.error().message.c_str());
        QVERIFY(gray(img, 19) > 250);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }
};

QTEST_GUILESS_MAIN(TstVolume)
#include "tst_volume.moc"
