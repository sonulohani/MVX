// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Native counterpart of the Qt Quick mesh viewer: shows the STL files of examples/assets (or of the
// directory given as argument), one checkbox + colour per mesh and the normal generation mode.
// GLFW-only mode: keys 1-9 toggle meshes, N cycles the normal mode, F frames the visible meshes.

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include <mvx/geometry/MeshIo.hpp>
#include <mvx/scene/Components.hpp>

#include <GLFW/glfw3.h>

#include "NativeApp.hpp"

using namespace mvx;
using namespace mvx::examples;

namespace {
struct Item {
    std::string name;
    TriangleMesh raw;              // as loaded (triangle soup)
    MeshHandle handle;
    Entity entity;
    bool visible = true;
    std::array<float, 3> color{0.91f, 0.86f, 0.75f};
    BoundingSphere bounds;
};
} // namespace

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX mesh viewer"});
    if (const int rc = app.parseArgs(argc, argv, "  [directory]   folder with .stl files (default: examples/assets)"); rc >= 0)
        return rc;
    EngineConfig config;
    config.rendering.sampleCount = 4;
    if (!app.init(config))
        return 1;

    // ---- load the meshes ---------------------------------------------------------------------------
    namespace fs = std::filesystem;
    const fs::path dir = app.positional().empty() ? fs::path(MVX_EXAMPLE_ASSETS_DIR) : fs::path(app.positional()[0]);
    std::vector<fs::path> files;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec))
        if (e.path().extension() == ".stl" || e.path().extension() == ".STL")
            files.push_back(e.path());
    std::sort(files.begin(), files.end());

    std::vector<Item> items;
    for (const auto& f : files) {
        auto loaded = loadStl(f.string());
        if (!loaded) {
            std::fprintf(stderr, "%s: %s\n", f.string().c_str(), loaded.error().message.c_str());
            continue;
        }
        Item it;
        it.name = f.stem().string();
        it.raw = std::move(loaded).value();
        it.entity = app.scene().createEntity(it.name);
        items.push_back(std::move(it));
    }
    if (items.empty())
        std::fprintf(stderr, "no .stl files in %s\n", dir.string().c_str());

    // (Re)builds the GPU-side meshes with the selected normal mode and writes the material.
    int normalMode = 0;
    float crease = 40.0f;
    auto rebuild = [&] {
        auto& lib = *app.engine().meshLibrary();
        for (auto& it : items) {
            TriangleMesh mesh = withNormals(it.raw, static_cast<NormalMode>(normalMode), crease);
            it.bounds = mesh.boundingSphere();
            if (auto added = lib.add(std::move(mesh))) {
                const MeshHandle old = std::exchange(it.handle, added.value());
                app.scene().addComponent<MeshComponent>(it.entity, MeshComponent{it.handle});
                if (lib.contains(old))
                    (void)lib.remove(old);
            }
        }
    };
    auto writeMaterial = [&](Item& it) {
        MaterialComponent mat;
        mat.baseColor = {it.color[0], it.color[1], it.color[2], 1.0f};
        app.scene().addComponent<MaterialComponent>(it.entity, mat);
        app.scene().setVisible(it.entity, it.visible);
    };
    // Fits the camera to the visible meshes (union of their bounding spheres' extents).
    auto frameVisible = [&] {
        Vec3 lo{1e30, 1e30, 1e30}, hi{-1e30, -1e30, -1e30};
        bool any = false;
        for (const auto& it : items) {
            if (!it.visible)
                continue;
            any = true;
            const auto& b = it.bounds;
            lo = {std::min(lo.x, b.center.x - b.radius), std::min(lo.y, b.center.y - b.radius), std::min(lo.z, b.center.z - b.radius)};
            hi = {std::max(hi.x, b.center.x + b.radius), std::max(hi.y, b.center.y + b.radius), std::max(hi.z, b.center.z + b.radius)};
        }
        if (any)
            app.frame((lo + hi) * 0.5, length(hi - lo) * 0.5);
    };
    rebuild();
    for (auto& it : items)
        writeMaterial(it);
    frameVisible();

    const std::vector<std::string> modes{"Vertex normals (smooth)", "Face normals (flat)", "Face-vertex normals (crease angle)"};
    app.setHelp("drag: orbit  right-drag: pan  wheel: zoom  1-9: toggle mesh  N: normals  F: frame  Esc: quit");

    Callbacks cb;
    cb.onUi = [&](Ui& ui) {
        ui.text("Meshes");
        ui.separator();
        for (std::size_t i = 0; i < items.size(); ++i) {
            Item& it = items[i];
            bool changed = ui.checkbox(it.name + "##vis" + std::to_string(i), it.visible);
            ui.sameLine();
            changed |= ui.colorEdit3("##col" + std::to_string(i), it.color);
            if (changed)
                writeMaterial(it);
        }
        if (items.empty())
            ui.textColored(1.0f, 0.4f, 0.3f, "No .stl files found");
        ui.separator();
        ui.text("Normals");
        bool regen = ui.combo("##normals", normalMode, modes);
        if (normalMode == 2)
            regen |= ui.slider("Crease angle##crease", crease, 1.0f, 90.0f, "%.0f deg");
        if (regen) {
            rebuild();
            for (auto& it : items)
                writeMaterial(it);
        }
        ui.separator();
        if (ui.button("Frame visible"))
            frameVisible();
            };
    cb.onKey = [&](int key) {
        if (key >= GLFW_KEY_1 && key <= GLFW_KEY_9 && std::size_t(key - GLFW_KEY_1) < items.size()) {
            Item& it = items[std::size_t(key - GLFW_KEY_1)];
            it.visible = !it.visible;
            writeMaterial(it);
        } else if (key == GLFW_KEY_N) {
            normalMode = (normalMode + 1) % 3;
            rebuild();
            for (auto& it : items)
                writeMaterial(it);
        } else if (key == GLFW_KEY_F) {
            frameVisible();
        }
            };
    return app.run(std::move(cb));
}
