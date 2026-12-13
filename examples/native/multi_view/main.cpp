// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Native counterpart of the Qt Quick multi-view example: two independent 3D views (own camera and orbit),
// each showing the STL mesh picked in its combo box. Both views render the same Scene; every view's mesh
// entity sits on its own render layer and the view renders only its layer (RenderOptions::layerMask).
// With Dear ImGui the views are side by side (NativeApp's second view). GLFW-only mode has one view:
// V switches which of the two it shows, Left/Right change that view's mesh, F frames it.
// Usage: mvx_native_multi_view [directory with .stl files]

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
struct Pane {
    Entity entity;
    MeshHandle handle;
    BoundingSphere bounds;
    int index = 0;   // selected file
};
} // namespace

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX multi-view", .width = 1400, .height = 700, .panelWidth = 300, .secondView = true});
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
    if (files.empty())
        std::fprintf(stderr, "no .stl files in %s\n", dir.string().c_str());

    const int nViews = app.hasSecondView() ? 2 : 1;
    Pane panes[2];
    std::string errors[2];
    int shown = 0;   // GLFW-only mode: the view that is displayed

    // Loads the selected file into the pane's entity and frames the view's camera on it.
    auto select = [&](int view, int index) {
        Pane& p = panes[view];
        if (files.empty())
            return;
        index = std::clamp(index, 0, int(files.size()) - 1);
        p.index = index;
        errors[view].clear();
        auto loaded = loadStl(files[std::size_t(index)].string());
        if (!loaded) {
            errors[view] = loaded.error().message;
            return;
        }
        TriangleMesh mesh = std::move(loaded).value();
        p.bounds = mesh.boundingSphere();
        auto& lib = *app.engine().meshLibrary();
        if (auto added = lib.add(std::move(mesh))) {
            const MeshHandle old = std::exchange(p.handle, added.value());
            app.scene().addComponent<MeshComponent>(p.entity, MeshComponent{p.handle});
            if (lib.contains(old))
                (void)lib.remove(old);
        }
        app.frame(p.bounds.center, std::max(p.bounds.radius, 1.0), nViews == 2 ? view : 0);
    };

    for (int v = 0; v < 2; ++v) {
        panes[v].entity = app.scene().createEntity(v == 0 ? "ViewA" : "ViewB");
        MaterialComponent mat;
        mat.baseColor = {0xe8 / 255.f, 0xdc / 255.f, 0xc0 / 255.f, 1.0f};
        app.scene().addComponent<MaterialComponent>(panes[v].entity, mat);
        app.scene().addComponent<RenderLayerComponent>(panes[v].entity, RenderLayerComponent{1u << v});
    }
    // The second view starts on the 4th mesh like the Qt Quick example (clamped when there are fewer).
    select(0, 0);
    select(1, std::min(3, std::max(int(files.size()) - 1, 0)));
    if (nViews == 1)
        app.frame(panes[0].bounds.center, std::max(panes[0].bounds.radius, 1.0));

    app.setHelp("drag: orbit  right-drag: pan  wheel: zoom  V: other view  Left/Right: mesh  F: frame  Esc: quit");

    Callbacks cb;
    cb.onUi = [&](Ui& ui) {
        for (int v = 0; v < nViews; ++v) {
            ui.text(v == 0 ? "Left view" : "Right view");
            int index = panes[v].index;
            ui.beginDisabled(files.empty());
            if (ui.combo(std::string("##mesh") + char('A' + v), index, names))
                select(v, index);
            ui.endDisabled();
            if (!errors[v].empty())
                ui.textColored(1.0f, 0.4f, 0.3f, errors[v]);
            ui.separator();
        }
        if (files.empty())
            ui.textColored(1.0f, 0.4f, 0.3f, "No .stl files found");
        ui.textWrapped("drag: orbit\nright-drag: pan\nwheel: zoom (per view)");
    };
    cb.onRenderOptions = [&](RenderOptions& o) {
        o.layerMask = 1u << (nViews == 2 ? int(o.viewIndex) : shown);
    };
    cb.onKey = [&](int key) {
        if (key == GLFW_KEY_V && nViews == 1) {
            shown = 1 - shown;
            app.frame(panes[shown].bounds.center, std::max(panes[shown].bounds.radius, 1.0));
        } else if (key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT) {
            const int v = nViews == 2 ? 0 : shown;
            select(v, panes[v].index + (key == GLFW_KEY_RIGHT ? 1 : -1));
            if (nViews == 1)
                app.frame(panes[v].bounds.center, std::max(panes[v].bounds.radius, 1.0));
        } else if (key == GLFW_KEY_F) {
            for (int v = 0; v < nViews; ++v)
                app.frame(panes[nViews == 2 ? v : shown].bounds.center, std::max(panes[nViews == 2 ? v : shown].bounds.radius, 1.0), v);
        }
    };
    return app.run(std::move(cb));
}
