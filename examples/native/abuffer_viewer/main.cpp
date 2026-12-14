// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// A-buffer order-independent transparency (TransparencyMode::ABuffer, native counterpart of the Qt Quick
// abuffer_viewer). The scene is built to break the other modes:
//  * up to 16 concentric translucent shells: their centres coincide, so whole-object sorting has no correct order,
//    depth peeling drops every shell beyond its layer limit and weighted blending smears the colours. The A-buffer
//    stores every fragment of a pixel in a list and sorts it, so all shells appear in the right order;
//  * three translucent plates that cut through each other: each pixel's order changes across the plates, which
//    no per-object order can express;
//  * an opaque rod pierces the shells (the lists only hold fragments in front of opaque geometry) and an optional
//    CT phantom volume encloses the plates: its rays are cut at every plate, so plates and volume interleave.
// The panel compares the modes, sizes the fragment pool (nodes per pixel) and shows how much of it a frame uses;
// shrink the pool to see dropped fragments reported. MSAA works with the A-buffer (start with msaa4 or msaa8):
// each sample is composited with the fragments that cover it.
// Usage: mvx_native_abuffer_viewer [sorted|wboit|peeling|abuffer] [msaa2|msaa4|msaa8] [volume] [shells]
// Mouse: left drag orbits, right drag pans, wheel zooms.
// GLFW-only mode: Tab mode, Up/Down shells, [ ] nodes per pixel, V volume, A animation, +/- opacity, F frame.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <mvx/geometry/MeshProvider.hpp>
#include <mvx/geometry/TriangleMesh.hpp>
#include <mvx/imaging/Phantom.hpp>
#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/rendering/Passes.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/volume/VolumeItem.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

#include <GLFW/glfw3.h>

#include "NativeApp.hpp"

using namespace mvx;
using namespace mvx::examples;

namespace {

constexpr int kMaxShells = 16;
constexpr Vec3 kShellCentre{-70, 0, 0};
constexpr Vec3 kPlatesCentre{70, 0, 0};

/// Hue (0..1) to a saturated RGB colour.
std::array<float, 3> hue(double h)
{
    const double r = std::clamp(std::abs(h * 6.0 - 3.0) - 1.0, 0.0, 1.0);
    const double g = std::clamp(2.0 - std::abs(h * 6.0 - 2.0), 0.0, 1.0);
    const double b = std::clamp(2.0 - std::abs(h * 6.0 - 4.0), 0.0, 1.0);
    return {float(0.15 + 0.85 * r), float(0.15 + 0.85 * g), float(0.15 + 0.85 * b)};
}

} // namespace

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX A-buffer transparency", .width = 1280, .height = 800});
    if (const int rc = app.parseArgs(argc, argv,
                                     "  [sorted|wboit|peeling|abuffer] [msaa2|msaa4|msaa8] [volume] [shells]\n"
                                     "      start mode (default abuffer), MSAA samples (default 1), show the volume,\n"
                                     "      shells (1..16, default 10)");
        rc >= 0)
        return rc;

    int mode = 3;
    int samples = 1;
    int shells = 10;
    bool showVolume = false;
    for (const std::string& a : app.positional()) {
        if (a == "volume")
            showVolume = true;
        else if (a == "sorted" || a == "wboit" || a == "peeling" || a == "abuffer")
            mode = a == "sorted" ? 0 : a == "wboit" ? 1 : a == "peeling" ? 2 : 3;
        else if (a.rfind("msaa", 0) == 0)
            samples = std::clamp(std::atoi(a.c_str() + 4), 1, 8);
        else
            shells = std::clamp(std::atoi(a.c_str()), 1, kMaxShells);
    }
    constexpr std::array<TransparencyMode, 4> kModes{TransparencyMode::Sorted, TransparencyMode::WeightedBlended,
                                                     TransparencyMode::DepthPeeling, TransparencyMode::ABuffer};
    const std::vector<std::string> modeNames{"Sorted (per object)", "Weighted blended (approximate)",
                                             "Depth peeling (4 layers)", "A-buffer (per-pixel lists)"};
    int nodesPerPixel = 16;

    auto meshes = std::make_shared<MeshLibrary>();
    auto volumes = std::make_shared<VolumeLibrary>();
    EngineConfig config;
    // The A-buffer works with MSAA; weighted blended and depth peeling fall back to sorted on a multisampled view.
    config.rendering.sampleCount = samples;
    config.rendering.transparency = kModes[std::size_t(mode)];
    config.rendering.depthPeelLayers = 4;
    config.rendering.aBufferNodesPerPixel = nodesPerPixel;
    config.rendering.clearColor = {0.06f, 0.07f, 0.09f, 1.0f};
    if (!app.init(config, [&](EngineBuilder& b) {
            b.setMeshProvider(meshes);
            b.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor());
            b.addRenderer(std::make_unique<VolumeRenderer>(volumes));
            // The translucent passes of every mode, so the mode can change while running (Engine::setTransparency).
            RenderGraph g;
            g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
            addTranslucentPassesForAllModes(g);
            b.setRenderGraph(std::move(g));
        }))
        return 1;

    Scene& scene = app.scene();
    auto addMesh = [&](const char* name, MeshHandle mesh, std::array<float, 3> rgb, float opacity, const Transform& t) {
        const Entity e = scene.createEntity(name);
        scene.addComponent<MeshComponent>(e, MeshComponent{mesh});
        MaterialComponent mat;
        mat.baseColor = {rgb[0], rgb[1], rgb[2], 1.0f};
        mat.opacity = opacity;
        mat.specular = 0.25f;
        scene.addComponent<MaterialComponent>(e, mat);
        scene.setLocalTransform(e, t);
        return e;
    };

    // --- exhibit 1: concentric shells pierced by an opaque rod ------------------------------------------------
    std::vector<Entity> shellEntities;
    for (int k = 0; k < kMaxShells; ++k) {
        const double radius = 8.0 + 3.4 * k;
        auto mesh = meshes->add(primitives::makeSphere(radius, 48, 24)).value();
        shellEntities.push_back(addMesh("Shell", mesh, hue(double(k) / kMaxShells), 0.25f,
                                        Transform::fromTranslation(kShellCentre)));
    }
    addMesh("Rod", meshes->add(primitives::makeCylinder(3.0, 150.0)).value(), {0.9f, 0.9f, 0.92f}, 1.0f,
            Transform::fromTranslation(kShellCentre));

    // --- exhibit 2: three plates cutting through each other, inside an optional CT volume --------------------
    const MeshHandle plateMesh = meshes->add(primitives::makeBox({90, 90, 2})).value();
    const std::array<std::array<float, 3>, 3> plateColours{{{0.95f, 0.3f, 0.25f}, {0.3f, 0.9f, 0.35f}, {0.3f, 0.5f, 1.0f}}};
    std::array<Entity, 3> plates{};
    for (int i = 0; i < 3; ++i)
        plates[std::size_t(i)] = addMesh("Plate", plateMesh, plateColours[std::size_t(i)], 0.45f, Transform{});

    auto phantom = makeCtPhantom(64, 2.0);   // 128 mm cube: soft tissue, bone sphere, lung cavity
    Entity volume;
    if (phantom) {
        if (auto handle = volumes->add(phantom.value())) {
            volume = scene.createEntity("Volume");
            VolumeComponent vc;
            vc.volume = handle.value();
            vc.window = {2000, 0};
            vc.transferFunction = TransferFunction({{0.00, {0, 0, 0, 0.0f}},
                                                    {0.45, {0, 0, 0, 0.0f}},
                                                    {0.50, {0.95f, 0.75f, 0.6f, 0.012f}},
                                                    {0.60, {0.95f, 0.75f, 0.6f, 0.012f}},
                                                    {0.75, {1.0f, 0.95f, 0.85f, 0.10f}},
                                                    {1.00, {1, 1, 1, 0.5f}}});
            vc.shaded = true;
            scene.addComponent<VolumeComponent>(volume, vc);
            scene.setLocalTransform(volume, Transform::fromTranslation(kPlatesCentre));
        }
    }

    // --- state ---------------------------------------------------------------------------------------------------
    float opacity = 0.25f;
    bool animate = true;
    double angle = 0.0;

    auto write = [&] {
        for (int k = 0; k < kMaxShells; ++k) {
            scene.setVisible(shellEntities[std::size_t(k)], k < shells);
            scene.patchComponent<MaterialComponent>(shellEntities[std::size_t(k)],
                                                    [&](MaterialComponent& m) { m.opacity = opacity; });
        }
        for (const Entity e : plates)
            scene.patchComponent<MaterialComponent>(e, [&](MaterialComponent& m) { m.opacity = std::min(1.0f, opacity * 1.8f); });
        if (!volume.isNull())
            scene.setVisible(volume, showVolume);
    };
    auto placePlates = [&] {
        // the three plates, tilted against each other and turning slowly about the vertical axis
        const Quat spin = quatFromAxisAngle({0, 1, 0}, angle);
        const std::array<Quat, 3> tilt{quatFromAxisAngle({1, 0, 0}, radians(90.0)), quatFromAxisAngle({0, 1, 0}, radians(90.0)),
                                       quatFromAxisAngle({1, 1, 0}, radians(35.0))};
        for (int i = 0; i < 3; ++i) {
            Transform t;
            t.translation = kPlatesCentre;
            t.rotation = spin * tilt[std::size_t(i)];
            scene.setLocalTransform(plates[std::size_t(i)], t);
        }
    };
    auto applyMode = [&] { app.engine().setTransparency(kModes[std::size_t(mode)], 4, nodesPerPixel); };
    write();
    placePlates();
    app.frame({0, 0, 0}, 110);

    app.setHelp("drag: orbit  Tab: mode  Up/Down: shells  [ ]: nodes/pixel  V: volume  A: animate  +/-: opacity  F: frame");
    Callbacks cb;
    cb.onFrame = [&](double dt) {
        if (!animate)
            return;
        angle += dt * 0.35;
        placePlates();
    };
    cb.onUi = [&](Ui& ui) {
        bool changed = false;
        if (ui.collapsingHeader("Transparency")) {
            if (ui.combo("##mode", mode, modeNames))
                applyMode();
            ui.beginDisabled(mode != 3);
            ui.text("Nodes per pixel (pool size)");
            if (ui.sliderInt("##nodes", nodesPerPixel, 1, 48))
                applyMode();
            ui.endDisabled();
            const TransparencyMode effective = app.engine().effectiveTransparency();
            if (effective != kModes[std::size_t(mode)])
                ui.textColored(1.0f, 0.55f, 0.3f, std::string("Unavailable with this view (") + std::to_string(samples) +
                                                      "x MSAA): drawing " + toString(effective));
            const char* explain[] = {
                "Sorted orders whole objects by their centres: the shells share one centre, so their order is "
                "arbitrary, and the crossing plates are wrong on one side of every intersection.",
                "Weighted blended needs no order, but it only approximates: the shells' colours blend into a "
                "muddy average.",
                "Depth peeling is exact for its first 4 layers per pixel; the inner shells are lost.",
                "The A-buffer stores every translucent fragment of a pixel in a linked list and sorts it at the end: "
                "exact for any number of shells, crossings included, and the volume is cut at the plates."};
            ui.textWrapped(explain[mode]);
        }
        if (ui.collapsingHeader("Pool")) {
            const ABufferStats st = app.engine().aBufferStats();
            const Size view = app.viewSize();
            const double pixels = double(std::max(1, view.width() * view.height()));
            char b[200];
            if (st.capacity == 0) {
                ui.text("(the A-buffer is not in use)");
            } else {
                std::snprintf(b, sizeof b, "fragments: %u of %u (%.0f%%)", st.fragments, st.capacity,
                              100.0 * double(st.fragments) / double(st.capacity));
                ui.text(b);
                std::snprintf(b, sizeof b, "average depth complexity: %.2f per pixel", double(st.fragments) / pixels);
                ui.text(b);
                std::snprintf(b, sizeof b, "GPU memory: %.1f MiB, %d samples", double(st.bytes) / (1024.0 * 1024.0), samples);
                ui.text(b);
                if (st.droppedFragments || st.truncatedPixels) {
                    std::snprintf(b, sizeof b, "overflow: %u fragments dropped, %u pixels truncated", st.droppedFragments,
                                  st.truncatedPixels);
                    ui.textColored(1.0f, 0.4f, 0.3f, b);
                } else {
                    ui.textColored(0.4f, 0.9f, 0.5f, "everything fits");
                }
            }
        }
        if (ui.collapsingHeader("Scene")) {
            ui.text("Shells");
            changed |= ui.sliderInt("##shells", shells, 1, kMaxShells);
            ui.text("Opacity");
            changed |= ui.slider("##opacity", opacity, 0.05f, 0.6f);
            changed |= ui.checkbox("Volume around the plates", showVolume);
            ui.checkbox("Turn the plates", animate);
            if (ui.button("Frame"))
                app.frame({0, 0, 0}, 110);
        }
        if (changed)
            write();
    };
    cb.onKey = [&](int key) {
        switch (key) {
        case GLFW_KEY_TAB: mode = (mode + 1) % 4; applyMode(); return;
        case GLFW_KEY_LEFT_BRACKET: nodesPerPixel = std::max(nodesPerPixel / 2, 1); applyMode(); return;
        case GLFW_KEY_RIGHT_BRACKET: nodesPerPixel = std::min(nodesPerPixel * 2, 48); applyMode(); return;
        case GLFW_KEY_UP: shells = std::min(shells + 1, kMaxShells); break;
        case GLFW_KEY_DOWN: shells = std::max(shells - 1, 1); break;
        case GLFW_KEY_V: showVolume = !showVolume; break;
        case GLFW_KEY_A: animate = !animate; return;
        case GLFW_KEY_EQUAL: case GLFW_KEY_KP_ADD: opacity = std::min(opacity + 0.05f, 0.6f); break;
        case GLFW_KEY_MINUS: case GLFW_KEY_KP_SUBTRACT: opacity = std::max(opacity - 0.05f, 0.05f); break;
        case GLFW_KEY_F: app.frame({0, 0, 0}, 110); return;
        default: return;
        }
        write();
    };
    return app.run(std::move(cb));
}
