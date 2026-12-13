// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Shared GPU resources across views (native counterpart of the Qt Quick shared_views): two views of one scene,
// each rendered by its OWN Engine, both over one Vulkan device. The second engine is created with
// EngineBuilder::shareResourcesWith(first), so the mesh and the volume are uploaded to the GPU once and both views
// draw from that copy (docs/adr/0014-shared-gpu-resources.md). Targets, pipelines and the streaming atlases stay
// per view.
// The panel shows the shared counters: views on the device, GPU bytes MVX tracks, mesh uploads and resident mesh
// bytes. Picking another mesh uploads it once, however many views show it. Each view has its own camera:
// left drag orbits, right drag pans, wheel zooms.
// GLFW-only mode (one view, one engine): Left/Right change the mesh, V toggles the volume, S prints the counters.
// Usage: mvx_native_shared_views [directory with .stl files]

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <mvx/geometry/MeshIo.hpp>
#include <mvx/imaging/Phantom.hpp>
#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/volume/VolumeItem.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

#include <GLFW/glfw3.h>

#include "NativeApp.hpp"

using namespace mvx;
using namespace mvx::examples;

namespace {

std::string megabytes(std::uint64_t bytes)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.2f MB", double(bytes) / (1024.0 * 1024.0));
    return b;
}

} // namespace

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX shared GPU resources", .width = 1400, .height = 700, .panelWidth = 320,
                   .secondView = true, .secondViewOwnEngine = true});
    if (const int rc = app.parseArgs(argc, argv, "  [directory]   folder with .stl files (default: examples/assets)"); rc >= 0)
        return rc;

    auto meshes = std::make_shared<MeshLibrary>();
    auto volumes = std::make_shared<VolumeLibrary>();
    EngineConfig config;
    config.rendering.sampleCount = 4;
    // Runs for the first engine and, with a second view, again for the second one (which shares the first's device
    // and adopts its mesh provider).
    if (!app.init(config, [&](EngineBuilder& b) {
            b.setMeshProvider(meshes);
            b.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor());
            b.addRenderer(std::make_unique<VolumeRenderer>(volumes));
        }))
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

    Scene& scene = app.scene();
    const Entity boneEntity = scene.createEntity("Mesh");
    {
        MaterialComponent mat;
        mat.baseColor = {0xe8 / 255.f, 0xdc / 255.f, 0xc0 / 255.f, 1.0f};
        scene.addComponent<MaterialComponent>(boneEntity, mat);
    }
    MeshHandle handle;
    BoundingSphere bounds;
    int index = 0;
    std::string error;
    bool showVolume = true;

    // The volume: a synthetic CT, shown beside the mesh (both views draw the same GPU texture).
    const Entity volumeEntity = scene.createEntity("Volume");
    if (auto phantom = makeCtPhantom(64, 2.0)) {
        if (auto h = volumes->add(phantom.value())) {
            VolumeComponent vc;
            vc.volume = h.value();
            vc.window = {2000, 0};
            vc.transferFunction = TransferFunction({{0.0, {0, 0, 0, 0.0f}},
                                                    {0.1, {0, 0, 0, 0.0f}},
                                                    {0.5, {0.95f, 0.55f, 0.45f, 0.03f}},
                                                    {0.56, {0.95f, 0.55f, 0.45f, 0.03f}},
                                                    {0.7, {1.0f, 0.92f, 0.8f, 0.12f}},
                                                    {1.0, {1, 1, 1, 0.7f}}});
            vc.shaded = true;
            scene.addComponent<VolumeComponent>(volumeEntity, vc);
        }
    }

    auto frameAll = [&] {
        const double r = std::max(bounds.radius, 1.0);
        for (int v = 0; v < (app.hasSecondView() ? 2 : 1); ++v)
            app.frame({bounds.center.x + r * 0.7, bounds.center.y, bounds.center.z}, r * 1.9, v);
    };
    auto select = [&](int newIndex) {
        if (files.empty())
            return;
        index = std::clamp(newIndex, 0, int(files.size()) - 1);
        error.clear();
        auto loaded = loadStl(files[std::size_t(index)].string());
        if (!loaded) {
            error = loaded.error().message;
            return;
        }
        TriangleMesh mesh = std::move(loaded).value();
        bounds = mesh.boundingSphere();
        if (auto added = meshes->add(std::move(mesh))) {
            const MeshHandle old = std::exchange(handle, added.value());
            scene.addComponent<MeshComponent>(boneEntity, MeshComponent{handle});
            if (meshes->contains(old))
                (void)meshes->remove(old);
        }
        // The volume sits to the right of the mesh.
        scene.setLocalTransform(volumeEntity, Transform::fromTranslation({bounds.center.x + bounds.radius * 1.4, bounds.center.y, bounds.center.z}));
        frameAll();
    };
    select(0);
    if (app.hasSecondView())
        app.orbit(1).setAzimuth(app.orbit(0).azimuth() + 140.0);   // look from another side

    auto stats = [&] {
        const auto& hub = app.graphics().sharedResources();
        std::vector<std::string> lines;
        lines.push_back("views on the device: " + std::to_string(hub->viewCount()));
        lines.push_back("GPU bytes tracked: " + megabytes(app.graphics().trackedGpuBytes()));
        lines.push_back("mesh uploads: " + std::to_string(app.engine().gpuMeshes().uploadCount()));
        lines.push_back("mesh bytes resident: " + megabytes(app.engine().gpuMeshes().residentBytes()));
        return lines;
    };

    app.setHelp("drag: orbit  right-drag: pan  wheel: zoom  Left/Right: mesh  V: volume  S: print counters  F: frame");
    Callbacks cb;
    cb.onUi = [&](Ui& ui) {
        ui.text("Mesh");
        int i = index;
        ui.beginDisabled(files.empty());
        if (ui.combo("##mesh", i, names))
            select(i);
        ui.endDisabled();
        if (!error.empty())
            ui.textColored(1.0f, 0.4f, 0.3f, error);
        if (ui.checkbox("Volume", showVolume))
            scene.setVisible(volumeEntity, showVolume);
        if (ui.button("Frame both views"))
            frameAll();
        ui.separator();
        ui.text("Shared GPU state");
        for (const std::string& l : stats())
            ui.text(l);
        ui.separator();
        ui.textWrapped("Two engines render this scene, one per view, over a single Vulkan device. The mesh and the "
                       "volume are uploaded once; the mesh upload counter goes up by one per mesh, not per view.");
    };
    cb.onKey = [&](int key) {
        if (key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT)
            select(index + (key == GLFW_KEY_RIGHT ? 1 : -1));
        else if (key == GLFW_KEY_V) {
            showVolume = !showVolume;
            scene.setVisible(volumeEntity, showVolume);
        } else if (key == GLFW_KEY_F)
            frameAll();
        else if (key == GLFW_KEY_S)
            for (const std::string& l : stats())
                std::printf("%s\n", l.c_str());
    };
    return app.run(std::move(cb));
}
