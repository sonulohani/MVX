// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Native counterpart of the Qt Quick bone picker: left click places a marker on the surface under the
// cursor (GPU picking, Engine::pickPoint), right click removes the last one. The panel lists the points,
// the distance between the last two and the angle of the last three.
// GLFW-only mode: Tab cycles the bone, U undoes, C clears, F frames. Usage: [directory with .stl files]

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include <mvx/geometry/MeshIo.hpp>
#include <mvx/scene/Components.hpp>

#include <GLFW/glfw3.h>

#include "BonePicker.hpp"
#include "NativeApp.hpp"

using namespace mvx;
using namespace mvx::examples;

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX bone point picking"});
    if (const int rc = app.parseArgs(argc, argv, "  [directory]   folder with .stl files (default: examples/assets)"); rc >= 0)
        return rc;
    EngineConfig config;
    config.rendering.sampleCount = 4;
    if (!app.init(config))
        return 1;

    namespace fs = std::filesystem;
    const fs::path dir = app.positional().empty() ? fs::path(MVX_EXAMPLE_ASSETS_DIR) : fs::path(app.positional()[0]);
    std::vector<fs::path> files;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec))
        if (e.path().extension() == ".stl" || e.path().extension() == ".STL")
            files.push_back(e.path());
    std::sort(files.begin(), files.end());
    std::vector<std::string> names;
    for (const auto& f : files)
        names.push_back(f.stem().string());

    auto& lib = *app.engine().meshLibrary();
    Scene& scene = app.scene();
    BonePicker picker;
    std::string error;

    const Entity boneEntity = scene.createEntity("Bone");
    MeshHandle boneMesh;
    double boneRadius = 1.0;
    Vec3 boneCenter;
    std::vector<Entity> markers;
    MeshHandle markerMesh;   // unit-sized sphere shared by all markers (scaled by the entity)

    auto frameBone = [&] {
        picker.clear();
        app.frame(boneCenter, std::max(boneRadius, 1.0));
    };
    auto loadBone = [&](int index) {
        error.clear();
        if (index < 0 || std::size_t(index) >= files.size())
            return;
        auto loaded = loadStl(files[std::size_t(index)].string());
        if (!loaded) {
            error = loaded.error().message;
            return;
        }
        TriangleMesh mesh = withNormals(loaded.value(), NormalMode::Vertex);
        const BoundingSphere b = mesh.boundingSphere();
        boneCenter = b.center;
        boneRadius = b.radius;
        if (auto added = lib.add(std::move(mesh))) {
            const MeshHandle old = std::exchange(boneMesh, added.value());
            scene.addComponent<MeshComponent>(boneEntity, MeshComponent{boneMesh});
            MaterialComponent mat;
            mat.baseColor = {0.91f, 0.86f, 0.75f, 1.0f};
            scene.addComponent<MaterialComponent>(boneEntity, mat);
            if (lib.contains(old))
                (void)lib.remove(old);
        } else {
            error = added.error().message;
        }
        // the markers are one small sphere per point, sized relative to the bone
        if (auto s = lib.add(primitives::makeSphere(std::max(boneRadius * 0.03, 1.0) * 0.5))) {
            const MeshHandle old = std::exchange(markerMesh, s.value());
            for (Entity e : markers)
                scene.addComponent<MeshComponent>(e, MeshComponent{markerMesh});
            if (lib.contains(old))
                (void)lib.remove(old);
        }
        frameBone();
    };

    // Keeps one entity per point (created on demand, hidden when unused); the last one is highlighted.
    auto syncMarkers = [&] {
        const auto& pts = picker.points();
        while (markers.size() < pts.size()) {
            const Entity e = scene.createEntity("Marker");
            scene.addComponent<MeshComponent>(e, MeshComponent{markerMesh});
            markers.push_back(e);
        }
        for (std::size_t i = 0; i < markers.size(); ++i) {
            const bool used = i < pts.size();
            scene.setVisible(markers[i], used);
            if (!used)
                continue;
            scene.setLocalTransform(markers[i], Transform::fromTranslation(pts[i]));
            MaterialComponent mat;
            const bool last = i + 1 == pts.size();
            mat.baseColor = last ? Vec4f{1.0f, 0.31f, 0.25f, 1.0f} : Vec4f{0.25f, 0.63f, 1.0f, 1.0f};
            scene.addComponent<MaterialComponent>(markers[i], mat);
        }
    };

    int current = 0;
    loadBone(current);
    syncMarkers();

    app.setHelp("click: place point  right-click: undo  Tab: next bone  U: undo  C: clear  F: frame  drag: orbit  wheel: zoom");

    Callbacks cb;
    cb.onClick = [&](Point pixel, int button) {
        if (button == GLFW_MOUSE_BUTTON_RIGHT) {
            picker.undo();
        } else if (button == GLFW_MOUSE_BUTTON_LEFT) {
            PickOptions po;
            po.viewport = app.viewSize();
            po.pixel = pixel;
            auto hit = app.engine().pickPoint(app.engine().extract(scene), app.camera(), po);
            if (!hit) {
                std::fprintf(stderr, "pick failed: %s\n", hit.error().message.c_str());
                return;
            }
            if (hit.value() && hit.value()->entity == boneEntity)   // ignore the markers themselves
                picker.add(hit.value()->position);
        }
        syncMarkers();
    };
    cb.onKey = [&](int key) {
        if (key == GLFW_KEY_TAB && !files.empty()) {
            current = (current + 1) % int(files.size());
            loadBone(current);
        } else if (key == GLFW_KEY_U) {
            picker.undo();
        } else if (key == GLFW_KEY_C) {
            picker.clear();
        } else if (key == GLFW_KEY_F) {
            app.frame(boneCenter, std::max(boneRadius, 1.0));
        }
        syncMarkers();
    };
    cb.onUi = [&](Ui& ui) {
        ui.beginDisabled(files.empty());
        if (ui.combo("##bone", current, names))
            loadBone(current);
        ui.endDisabled();
        ui.separator();
        for (const std::string& line : picker.summaryLines())
            ui.textWrapped(line);
        ui.separator();
        const bool none = picker.points().empty();
        ui.beginDisabled(none);
        bool changed = false;
        if (ui.button("Undo")) {
            picker.undo();
            changed = true;
        }
        ui.sameLine();
        if (ui.button("Clear")) {
            picker.clear();
            changed = true;
        }
        ui.endDisabled();
        if (changed)
            syncMarkers();
        if (!error.empty())
            ui.textColored(1.0f, 0.4f, 0.3f, error);
        if (files.empty())
            ui.textColored(1.0f, 0.4f, 0.3f, "No .stl files found");
        ui.separator();
        ui.textWrapped("click: place point\nright-click: undo\ndrag: orbit, right-drag: pan, wheel: zoom");
    };
    return app.run(std::move(cb));
}
