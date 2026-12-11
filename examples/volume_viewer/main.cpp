// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Renders a synthetic CT phantom four ways (DVR, MIP, axial and coronal slice) into one
// PNG and prints a few measurements. Usage: mvx_example_volume_viewer [output.png]

#include <QGuiApplication>
#include <QImage>
#include <QPainter>

#include <cstdio>

#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/imaging/Phantom.hpp>
#include <mvx/medical/Measurements.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

using namespace mvx;

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    const QString out = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("volume_viewer.png");

    auto phantom = makeCtPhantom(96, 1.5);
    if (!phantom) {
        std::fprintf(stderr, "phantom: %s\n", phantom.error().message.c_str());
        return 1;
    }
    auto library = std::make_shared<VolumeLibrary>();
    const VolumeHandle handle = library->add(phantom.value()).value();
    const VolumeGeometry geometry = phantom.value()->geometry();

    EngineConfig config;
    config.graphics.validationEnabled = true;
    config.rendering.sampleCount = 1;
    EngineBuilder builder;
    builder.setConfig(config)
        .setLogger(std::make_shared<StderrLogger>(LogLevel::Info))
        .addExtractor<VolumeComponent, VolumeItem>(volumeExtractor())
        .addRenderer(std::make_unique<VolumeRenderer>(library));
    auto built = builder.build();
    if (!built) {
        std::fprintf(stderr, "engine build failed: %s\n", built.error().message.c_str());
        return 1;
    }
    Engine& engine = *built.value();
    auto target = OffscreenTarget::create(engine.graphics(), QSize(320, 320));
    if (!target)
        return 1;

    Scene scene;
    const Entity camera = scene.createEntity("Camera");
    CameraComponent cam;
    cam.projection = CameraComponent::Projection::Orthographic;
    cam.orthoHeight = 180.0;
    scene.addComponent<CameraComponent>(camera, cam);

    const Entity volume = scene.createEntity("Volume");
    VolumeComponent vc;
    vc.volume = handle;
    scene.addComponent<VolumeComponent>(volume, vc);

    auto look = [&](Transform t) { scene.setLocalTransform(camera, t); };
    auto render = [&]() {
        QImage img;
        RenderOptions opts;
        opts.readback = [&](QImage i) { img = std::move(i); };
        auto r = engine.render(scene, camera, RenderTargetInfo::fromOffscreen(*target.value()), opts);
        if (!r)
            std::fprintf(stderr, "render failed: %s\n", r.error().message.c_str());
        return img;
    };
    auto setup = [&](auto fn) { scene.patchComponent<VolumeComponent>(volume, fn); };

    QImage tiles[4];
    const Transform front = Transform::fromTranslation({0, 0, 400});

    // 1. DVR, rotated, shaded, bone/soft-tissue transfer function
    scene.setLocalTransform(volume, Transform{{0, 0, 0}, quatFromAxisAngle({0, 1, 0}, radians(35.0)) *
                                                              quatFromAxisAngle({1, 0, 0}, radians(-20.0)), {1, 1, 1}});
    look(front);
    setup([](VolumeComponent& v) {
        v.mode = VolumeRenderMode::Dvr;
        v.window = {1800, 150}; // -750 .. 1050 HU
        v.shaded = true;
        v.transferFunction = TransferFunction({{0.0, {0, 0, 0, 0}},
                                               {0.38, {0.5f, 0.3f, 0.2f, 0.0f}},
                                               {0.48, {0.9f, 0.6f, 0.45f, 0.08f}},
                                               {0.62, {0.9f, 0.6f, 0.45f, 0.08f}},
                                               {0.66, {1, 0.95f, 0.85f, 0.9f}},
                                               {1.0, {1, 1, 1, 1}}});
    });
    tiles[0] = render();

    // 2. MIP, unrotated
    scene.setLocalTransform(volume, Transform{});
    setup([](VolumeComponent& v) {
        v.mode = VolumeRenderMode::Mip;
        v.shaded = false;
        v.window = WindowLevel::bone();
        v.transferFunction = TransferFunction::opaqueGrayscale();
    });
    tiles[1] = render();

    // 3. axial slice (soft-tissue window)
    setup([&](VolumeComponent& v) {
        v.mode = VolumeRenderMode::Slice;
        v.window = {1500, -300};
        v.slice = SlicePlane::alongVoxelAxis(geometry, 2, 0.5);
    });
    tiles[2] = render();

    // 4. coronal slice, seen from above
    look(Transform{{0, 400, 0}, quatFromAxisAngle({1, 0, 0}, radians(-90.0)), {1, 1, 1}});
    setup([&](VolumeComponent& v) { v.slice = SlicePlane::alongVoxelAxis(geometry, 1, 0.5); });
    tiles[3] = render();

    QImage sheet(640, 640, QImage::Format_RGBA8888);
    sheet.fill(Qt::black);
    QPainter p(&sheet);
    for (int i = 0; i < 4; ++i)
        p.drawImage((i % 2) * 320, (i / 2) * 320, tiles[i].convertToFormat(QImage::Format_RGBA8888));
    p.end();
    sheet.save(out);

    const auto& v = *phantom.value();
    auto bone = sphereStatistics(v, {0.3 * 72, 0, 0}, 10.0);
    std::printf("saved %s\n", qPrintable(out));
    if (bone)
        std::printf("bone ROI: mean %.0f HU (n=%zu, %.0f mm3)\n", bone.value().mean, bone.value().voxelCount,
                    bone.value().volumeMm3);
    std::printf("bone (>= 700 HU) volume: %.0f mm3\n", thresholdVolumeMm3(v, 700, 3000));
    return 0;
}
