// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Native counterpart of the Qt Quick viewer: a cylinder and a translucent sphere declared in code.
// Left drag orbits, right drag pans, the wheel zooms. No controls (same as the QML example).

#include <mvx/geometry/TriangleMesh.hpp>
#include <mvx/scene/Components.hpp>

#include "NativeApp.hpp"

using namespace mvx;
using namespace mvx::examples;

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX viewer", .width = 960, .height = 600});
    if (const int rc = app.parseArgs(argc, argv); rc >= 0)
        return rc;
    EngineConfig config;
    config.rendering.sampleCount = 4;
    if (!app.init(config))
        return 1;

    auto& lib = *app.engine().meshLibrary();
    // A mesh primitive, its colour, opacity and position (mm), as MeshView does in QML.
    auto add = [&](const char* name, TriangleMesh mesh, Vec3 pos, std::array<float, 3> rgb, float opacity) {
        auto handle = lib.add(std::move(mesh));
        if (!handle)
            return;
        Scene& scene = app.scene();
        const Entity e = scene.createEntity(name);
        scene.addComponent<MeshComponent>(e, MeshComponent{handle.value()});
        MaterialComponent mat;
        mat.baseColor = {rgb[0], rgb[1], rgb[2], 1.0f};
        scene.addComponent<MaterialComponent>(e, mat);
        RenderPropertiesComponent props;
        props.opacity = opacity;
        scene.addComponent<RenderPropertiesComponent>(e, props);
        scene.setLocalTransform(e, Transform::fromTranslation(pos));
    };
    add("Cylinder", primitives::makeCylinder(15.0, 160.0), {0, 0, -80}, {0xe8 / 255.f, 0xdc / 255.f, 0xc0 / 255.f}, 1.0f);
    add("Sphere", primitives::makeSphere(25.0), {0, 0, 90}, {0x4a / 255.f, 0xa3 / 255.f, 0xff / 255.f}, 0.5f);
    app.frame({0, 0, 0}, 120);

    app.setHelp("drag: orbit  right-drag: pan  wheel: zoom  Esc: quit");
    Callbacks cb;
    cb.onUi = [](Ui& ui) {
        ui.text("Cylinder + translucent sphere");
        ui.separator();
        ui.textWrapped("drag: orbit\nright-drag: pan\nwheel: zoom");
    };
    return app.run(std::move(cb));
}
