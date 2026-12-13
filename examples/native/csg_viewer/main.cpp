// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Native counterpart of the Qt Quick CSG viewer: GPU CSG preview of a sphere cut by a moving box and painted
// by a second one. Nothing is remeshed; the tools only move. Left drag orbits, right drag pans, wheel zooms.
// GLFW-only mode: Tab cycles the surface mode, +/- the base opacity, Left/Right moves the cutting tool,
// Up/Down moves the paint tool.

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include <mvx/csg/CsgComponent.hpp>
#include <mvx/csg/CsgModel.hpp>
#include <mvx/csg/CsgRenderer.hpp>
#include <mvx/geometry/MeshProvider.hpp>
#include <mvx/geometry/TriangleMesh.hpp>
#include <mvx/scene/Components.hpp>

#include <GLFW/glfw3.h>

#include "NativeApp.hpp"

using namespace mvx;
using namespace mvx::examples;

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX GPU CSG preview", .width = 1000, .height = 700});
    if (const int rc = app.parseArgs(argc, argv); rc >= 0)
        return rc;

    // The CSG extractor reads the operand meshes through the same provider the engine renders from.
    auto library = std::make_shared<MeshLibrary>();
    if (!app.init(EngineConfig{}, [&](EngineBuilder& b) {
            b.setMeshProvider(library);
            b.addSceneExtractor(csgSceneExtractor(library));
            b.addRenderer<CsgRenderer>();
            b.setRenderGraph(makeCsgRenderGraph());
        }))
        return 1;

    Scene& scene = app.scene();
    auto addOperand = [&](const char* name, TriangleMesh mesh, CsgComponent csg, std::array<float, 3> rgb) {
        auto handle = library->add(std::move(mesh));
        if (!handle)
            return Entity{};
        const Entity e = scene.createEntity(name);
        scene.addComponent<MeshComponent>(e, MeshComponent{handle.value()});
        MaterialComponent mat;
        mat.baseColor = {rgb[0], rgb[1], rgb[2], 1.0f};
        scene.addComponent<MaterialComponent>(e, mat);
        scene.addComponent<CsgComponent>(e, csg);
        return e;
    };
    CsgComponent baseCsg;   // the base
    baseCsg.role = CsgRole::Base;
    baseCsg.instanceId = 1;
    CsgComponent cutCsg;    // cuts a pocket, cut faces in the tool's colour
    cutCsg.role = CsgRole::Subtract;
    cutCsg.targetId = 1;
    cutCsg.colorCutFaces = true;
    CsgComponent paintCsg;  // paints what it contains and shows its interior
    paintCsg.role = CsgRole::Paint;
    paintCsg.targetId = 1;
    paintCsg.paintInside = true;
    const Entity base = addOperand("Base", primitives::makeSphere(40.0), baseCsg, {0xe8 / 255.f, 0xdc / 255.f, 0xc0 / 255.f});
    const Entity cut = addOperand("Cut", primitives::makeBox({30, 30, 30}), cutCsg, {0x3a / 255.f, 0x9d / 255.f, 0x5d / 255.f});
    const Entity paint = addOperand("Paint", primitives::makeBox({30, 30, 30}), paintCsg, {0xd0 / 255.f, 0x40 / 255.f, 0x40 / 255.f});
    // The visualizer settings (CSGVisualizer { maxLayers: 6; fragmentsPerPixel: 16 }).
    scene.addComponent<CsgSettingsComponent>(scene.createEntity("CSGVisualizer"), CsgSettingsComponent{6, 16});

    int mode = 0;
    float opacity = 0.6f, cutX = 0.0f, paintY = 0.0f;
    const std::vector<std::string> modes{"Front", "Front and back", "All layers"};
    auto write = [&] {
        CsgComponent c = baseCsg;
        c.surfaceMode = static_cast<CsgSurfaceMode>(mode);
        scene.addComponent<CsgComponent>(base, c);
        RenderPropertiesComponent props;
        props.opacity = opacity;
        scene.addComponent<RenderPropertiesComponent>(base, props);
        scene.setLocalTransform(cut, Transform::fromTranslation({cutX, 0, 30}));
        scene.setLocalTransform(paint, Transform::fromTranslation({-20, paintY, -10}));
    };
    write();
    app.frame({0, 0, 0}, 55);

    app.setHelp("drag: orbit  right-drag: pan  wheel: zoom  Tab: mode  +/-: opacity  Left/Right: cut tool  Up/Down: paint tool");
    Callbacks cb;
    cb.onUi = [&](Ui& ui) {
        bool changed = ui.combo("##mode", mode, modes);
        ui.text("Base opacity");
        changed |= ui.slider("##opacity", opacity, 0.2f, 1.0f);
        ui.text("Subtract tool x");
        changed |= ui.slider("##cutx", cutX, -40.0f, 40.0f, "%.1f");
        ui.text("Paint tool y");
        changed |= ui.slider("##painty", paintY, -40.0f, 40.0f, "%.1f");
        if (changed)
            write();
    };
    cb.onKey = [&](int key) {
        switch (key) {
        case GLFW_KEY_TAB: mode = (mode + 1) % 3; break;
        case GLFW_KEY_EQUAL: case GLFW_KEY_KP_ADD: opacity = std::min(opacity + 0.1f, 1.0f); break;
        case GLFW_KEY_MINUS: case GLFW_KEY_KP_SUBTRACT: opacity = std::max(opacity - 0.1f, 0.2f); break;
        case GLFW_KEY_LEFT: cutX = std::max(cutX - 5.0f, -40.0f); break;
        case GLFW_KEY_RIGHT: cutX = std::min(cutX + 5.0f, 40.0f); break;
        case GLFW_KEY_DOWN: paintY = std::max(paintY - 5.0f, -40.0f); break;
        case GLFW_KEY_UP: paintY = std::min(paintY + 5.0f, 40.0f); break;
        default: return;
        }
        write();
    };
    return app.run(std::move(cb));
}
