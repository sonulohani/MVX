// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// A separate consuming application: it defines its own component, extractor,
// renderer and render pass, replaces the render graph, and renders a small
// "femur + implant + landmark" hierarchy to a PNG. No MVX source is modified.
//
// Usage: mvx_example_custom_extension [output.png]

#include "Consumer.hpp"

#include <mvx/rendering/MeshRenderer.hpp>

#include <cmath>
#include <cstdio>

int main(int argc, char** argv)
{
    const std::string out = argc > 1 ? argv[1] : "custom_extension.png";

    mvx::EngineConfig config;
    config.graphics.validationEnabled = true;

    mvx::EngineBuilder builder;
    builder.setConfig(config)
        .setLogger(std::make_shared<mvx::StderrLogger>(mvx::LogLevel::Info))
        .addRenderer<mvx::MeshRenderer>();
    consumer::install(builder);

    auto built = builder.build();
    if (!built) {
        std::fprintf(stderr, "engine build failed: %s\n", built.error().message.c_str());
        return 1;
    }
    auto& engine = *built.value();

    auto femurMesh = engine.meshLibrary()->add(mvx::primitives::makeCylinder(12.0, 120.0)).value();
    auto implantMesh = engine.meshLibrary()->add(mvx::primitives::makeSphere(18.0)).value();

    mvx::Scene scene;
    const auto camera = scene.createEntity("Camera");
    scene.addComponent<mvx::CameraComponent>(camera, mvx::CameraComponent{});
    mvx::Transform camT;
    camT.translation = {0, 0, 320};
    scene.setLocalTransform(camera, camT);

    const auto patient = scene.createEntity("Patient");
    mvx::Transform patientT;
    patientT.rotation = mvx::quatFromAxisAngle({1, 0, 0}, mvx::radians(-75));
    patientT.translation = {0, 40, 0};
    scene.setLocalTransform(patient, patientT);

    const auto femur = scene.createEntity("Femur", patient);
    scene.addComponent<mvx::MeshComponent>(femur, mvx::MeshComponent{femurMesh});
    mvx::MaterialComponent bone;
    bone.baseColor = {0.9f, 0.86f, 0.75f, 1};
    scene.addComponent<mvx::MaterialComponent>(femur, bone);
    mvx::Transform femurT;
    femurT.translation = {0, 0, -60};
    scene.setLocalTransform(femur, femurT);

    const auto implant = scene.createEntity("Implant", femur);
    scene.addComponent<mvx::MeshComponent>(implant, mvx::MeshComponent{implantMesh});
    mvx::MaterialComponent metal;
    metal.baseColor = {0.35f, 0.55f, 0.95f, 1};
    metal.opacity = 0.6f;
    scene.addComponent<mvx::MaterialComponent>(implant, metal);
    scene.setLocalTransform(implant, mvx::Transform::fromTranslation({0, 0, 120}));

    const auto landmark = scene.createEntity("Landmark", implant); // application component
    scene.addComponent<consumer::LandmarkComponent>(landmark, consumer::LandmarkComponent{4.0f, {1, 0.9f, 0.1f, 1}});
    scene.setLocalTransform(landmark, mvx::Transform::fromTranslation({22, 0, 0}));

    auto target = mvx::OffscreenTarget::create(engine.graphics(), mvx::Size(800, 600));
    if (!target) {
        std::fprintf(stderr, "target: %s\n", target.error().message.c_str());
        return 1;
    }
    mvx::Image image;
    mvx::RenderOptions opts;
    opts.readback = [&](mvx::Image img) { image = std::move(img); };
    auto stats = engine.render(scene, camera, mvx::RenderTargetInfo::fromOffscreen(*target.value()), opts);
    if (!stats) {
        std::fprintf(stderr, "render: %s\n", stats.error().message.c_str());
        return 1;
    }
    // Pick at the landmark's projection: the application's renderer answers through the same API as MVX's.
    {
        const mvx::Vec3 at = mvx::transformPoint(scene.getWorldTransform(landmark), {0, 0, 0});
        const mvx::CameraComponent component{};
        const double half = std::tan(component.fovY * 0.5);
        const mvx::Vec3 v = at - mvx::Vec3{0, 0, 320}; // the camera looks down -Z
        mvx::PickOptions options;
        options.viewport = mvx::Size(800, 600);
        options.pixel = mvx::Point(int((1.0 + v.x / (-v.z * half * 800.0 / 600.0)) * 400.0),
                                   int((1.0 - v.y / (-v.z * half)) * 300.0));
        auto hit = engine.pickPoint(engine.extract(scene), camera, options);
        if (hit && hit.value()) {
            if (const auto* custom = hit.value()->as<mvx::CustomPickDetail>())
                std::printf("picked landmark %d, radius %.1f\n", int(custom->element), std::any_cast<float>(custom->data));
            else
                std::printf("picked entity %u\n", hit.value()->entity.id);
        } else {
            std::printf("nothing under the landmark's pixel\n");
        }
    }
    std::printf("passes=%u draws=%u uploads=%u validation=%d\n", stats.value().passesExecuted,
                stats.value().drawCalls, stats.value().meshUploads, int(engine.graphics().validationMessageCount()));
    return image.savePng(out) ? 0 : 1;
}
