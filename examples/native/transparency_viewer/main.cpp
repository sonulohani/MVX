// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Unified transparency, mesh-volume compositing and CSG picking in one scene (native counterpart of the
// Qt Quick transparency_viewer):
//  * a synthetic CT volume (direct volume rendering) shares the scene with translucent meshes, an opaque
//    cylinder inside it, a translucent CSG solid (sphere cut by a box and painted by another) and a line
//    box. All of them go through the same transparency mode: Sorted, Weighted blended, Depth peeling or A-buffer;
//  * volume rays end at the opaque cylinder (also from inside the volume: scroll the wheel to enter it) and
//    with depth peeling or the A-buffer the translucent meshes inside the volume interleave with it correctly;
//  * a click picks with Engine::pickPoint: the panel shows the surface type (mesh, CSG base, cut face, paint
//    interior), the CSG tool, the normal and the exact world point, plus the nearest triangle and vertex of
//    the mesh (pickSurfaceCoordinates). The nearest of a mesh hit and a CSG hit wins.
// Usage: mvx_native_transparency_viewer [sorted|wboit|peeling|abuffer] [layers]
// Mouse: left drag orbits, right drag pans, wheel zooms, click picks.
// GLFW-only mode: Tab transparency mode, [ ] peel layers (A-buffer: nodes per pixel), V volume on/off, +/- mesh opacity, Left/Right moves
// the cutting tool, Up/Down the paint tool, F frames the scene.

#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <mvx/csg/CsgComponent.hpp>
#include <mvx/csg/CsgModel.hpp>
#include <mvx/csg/CsgRenderer.hpp>
#include <mvx/geometry/MeshProvider.hpp>
#include <mvx/geometry/TriangleMesh.hpp>
#include <mvx/imaging/Phantom.hpp>
#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/rendering/PickCoordinates.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/volume/LineOverlay.hpp>
#include <mvx/volume/VolumeItem.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

#include <GLFW/glfw3.h>

#include "NativeApp.hpp"

using namespace mvx;
using namespace mvx::examples;

namespace {

constexpr double kHalf = 64.0;   // the phantom is a 128 mm cube centred on the origin
constexpr Vec3 kCsgCentre{0, 0, 90};

const char* surfaceName(PickSurface s)
{
    switch (s) {
    case PickSurface::Mesh: return "mesh";
    case PickSurface::CsgBase: return "CSG base surface";
    case PickSurface::CsgCutFace: return "CSG cut face";
    case PickSurface::CsgPaintInterior: return "CSG paint interior";
    case PickSurface::Volume: return "volume";
    case PickSurface::VolumeSlice: return "volume slice";
    case PickSurface::Annotation: return "annotation";
    case PickSurface::Custom: return "custom";
    case PickSurface::Segmentation: return "segmentation";
    case PickSurface::SegmentationSlice: return "segmentation slice";
    }
    return "?";
}

std::string fmt(const Vec3& v)
{
    char b[96];
    std::snprintf(b, sizeof b, "%.1f, %.1f, %.1f", v.x, v.y, v.z);
    return b;
}

} // namespace

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX unified transparency", .width = 1280, .height = 800});
    if (const int rc = app.parseArgs(argc, argv,
                                     "  [sorted|wboit|peeling|abuffer] [layers]   start mode (default sorted) and depth peel layers (1..8, default 4)");
        rc >= 0)
        return rc;

    int mode = 0;
    int layers = 4;
    for (const std::string& a : app.positional()) {
        if (a == "wboit" || a == "peeling" || a == "sorted" || a == "abuffer")
            mode = a == "wboit" ? 1 : a == "peeling" ? 2 : a == "abuffer" ? 3 : 0;
        else
            layers = std::clamp(std::atoi(a.c_str()), 1, 8);
    }
    constexpr std::array<TransparencyMode, 4> kModes{TransparencyMode::Sorted, TransparencyMode::WeightedBlended,
                                                     TransparencyMode::DepthPeeling, TransparencyMode::ABuffer};
    const std::vector<std::string> modeNames{"Sorted", "Weighted blended (approximate)", "Depth peeling (exact)",
                                             "A-buffer (exact, per-pixel lists)"};
    int aBufferNodes = 8;

    auto meshes = std::make_shared<MeshLibrary>();
    auto volumes = std::make_shared<VolumeLibrary>();
    EngineConfig config;
    config.rendering.sampleCount = 1;   // weighted blended and depth peeling need a single-sampled target
    config.rendering.transparency = kModes[std::size_t(mode)];
    config.rendering.depthPeelLayers = layers;
    config.rendering.aBufferNodesPerPixel = aBufferNodes;
    if (!app.init(config, [&](EngineBuilder& b) {
            b.setMeshProvider(meshes);
            b.addSceneExtractor(csgSceneExtractor(meshes));
            b.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor());
            b.addExtractor<LineOverlayComponent, LineOverlayItem>(lineOverlayExtractor());
            b.addRenderer<CsgRenderer>();
            b.addRenderer(std::make_unique<VolumeRenderer>(volumes));
            b.addRenderer<LineOverlayRenderer>();
            // This graph holds the translucent passes of every mode, so the mode can change while running
            // (Engine::setTransparency).
            b.setRenderGraph(makeCsgRenderGraph());
        }))
        return 1;

    Scene& scene = app.scene();
    auto addMesh = [&](const char* name, TriangleMesh mesh, std::array<float, 3> rgb, float opacity, Vec3 at) {
        auto handle = meshes->add(std::move(mesh));
        const Entity e = scene.createEntity(name);
        scene.addComponent<MeshComponent>(e, MeshComponent{handle.value()});
        MaterialComponent mat;
        mat.baseColor = {rgb[0], rgb[1], rgb[2], 1.0f};
        mat.opacity = opacity;
        scene.addComponent<MaterialComponent>(e, mat);
        scene.setLocalTransform(e, Transform::fromTranslation(at));
        return e;
    };

    // --- the volume: a CT phantom (soft-tissue body, bone sphere at +x, lung cavity at -x) -------------
    auto phantom = makeCtPhantom(64, 2.0);
    if (!phantom) {
        std::fprintf(stderr, "phantom: %s\n", phantom.error().message.c_str());
        return 1;
    }
    auto volumeHandle = volumes->add(phantom.value());
    if (!volumeHandle) {
        std::fprintf(stderr, "volume: %s\n", volumeHandle.error().message.c_str());
        return 1;
    }
    const Entity volume = scene.createEntity("Volume");
    {
        VolumeComponent vc;
        vc.volume = volumeHandle.value();
        vc.window = {2000, 0};   // -1000 .. 1000 HU maps to 0..1
        vc.transferFunction = TransferFunction({{0.00, {0, 0, 0, 0.0f}},
                                                {0.10, {0, 0, 0, 0.0f}},
                                                {0.15, {0.45f, 0.65f, 1.0f, 0.02f}},   // lung
                                                {0.30, {0, 0, 0, 0.0f}},
                                                {0.50, {0.95f, 0.55f, 0.45f, 0.03f}},  // soft tissue
                                                {0.56, {0.95f, 0.55f, 0.45f, 0.03f}},
                                                {0.70, {1.0f, 0.92f, 0.8f, 0.12f}},
                                                {1.00, {1, 1, 1, 0.7f}}});               // bone
        vc.shaded = true;
        scene.addComponent<VolumeComponent>(volume, vc);
    }
    // The outline of the volume's bounds.
    const Entity outline = scene.createEntity("Outline");
    {
        LineOverlayComponent lines;
        const double h = kHalf;
        const Vec4f yellow{1.0f, 0.85f, 0.2f, 1.0f};
        const Vec3 c[8] = {{-h, -h, -h}, {h, -h, -h}, {h, h, -h}, {-h, h, -h}, {-h, -h, h}, {h, -h, h}, {h, h, h}, {-h, h, h}};
        lines.addPolyline({c[0], c[1], c[2], c[3]}, yellow, true);
        lines.addPolyline({c[4], c[5], c[6], c[7]}, yellow, true);
        for (int i = 0; i < 4; ++i)
            lines.addPolyline({c[i], c[i + 4]}, yellow);
        scene.addComponent<LineOverlayComponent>(outline, lines);
    }

    // --- meshes inside and around the volume ---------------------------------------------------------
    addMesh("Opaque cylinder", primitives::makeCylinder(7.0, 70.0), {0.95f, 0.45f, 0.1f}, 1.0f, {0, -22, 0});
    const Entity sphere = addMesh("Blue sphere", primitives::makeSphere(26.0), {0.25f, 0.5f, 1.0f}, 0.4f, {28, 10, 14});
    const Entity box = addMesh("Green box", primitives::makeBox({38, 38, 38}), {0.25f, 0.85f, 0.4f}, 0.4f, {-28, -6, -10});
    const Entity slab = addMesh("Violet slab", primitives::makeBox({90, 8, 60}), {0.7f, 0.35f, 0.9f}, 0.3f, {0, 24, 6});
    const std::array<Entity, 3> translucent{sphere, box, slab};
    const Entity marker = addMesh("Pick marker", primitives::makeSphere(2.0, 12, 6), {1, 1, 1}, 1.0f, {0, 0, -1000});

    // --- CSG: a translucent sphere above the volume, cut by one box and painted by another --------------
    auto addOperand = [&](const char* name, TriangleMesh mesh, CsgComponent csg, std::array<float, 3> rgb) {
        auto handle = meshes->add(std::move(mesh));
        const Entity e = scene.createEntity(name);
        scene.addComponent<MeshComponent>(e, MeshComponent{handle.value()});
        MaterialComponent mat;
        mat.baseColor = {rgb[0], rgb[1], rgb[2], 1.0f};
        scene.addComponent<MaterialComponent>(e, mat);
        scene.addComponent<CsgComponent>(e, csg);
        return e;
    };
    CsgComponent baseCsg;
    baseCsg.role = CsgRole::Base;
    baseCsg.instanceId = 1;
    CsgComponent cutCsg;
    cutCsg.role = CsgRole::Subtract;
    cutCsg.targetId = 1;
    cutCsg.colorCutFaces = true;
    CsgComponent paintCsg;
    paintCsg.role = CsgRole::Paint;
    paintCsg.targetId = 1;
    paintCsg.paintInside = true;
    const Entity csgBase = addOperand("CSG base", primitives::makeSphere(24.0), baseCsg, {0.9f, 0.86f, 0.75f});
    const Entity csgCut = addOperand("CSG cut tool", primitives::makeBox({22, 22, 22}), cutCsg, {0.25f, 0.65f, 0.4f});
    const Entity csgPaint = addOperand("CSG paint tool", primitives::makeBox({22, 22, 22}), paintCsg, {0.85f, 0.25f, 0.25f});
    scene.addComponent<CsgSettingsComponent>(scene.createEntity("CSGVisualizer"), CsgSettingsComponent{6, 16});

    // --- state and its write-back to the scene -----------------------------------------------------------
    bool showVolume = true;
    float volumeOpacity = 1.0f, meshOpacity = 0.4f, csgOpacity = 0.55f, cutX = 4.0f, paintY = 0.0f;

    auto write = [&] {
        scene.patchComponent<VolumeComponent>(volume, [&](VolumeComponent& vc) { vc.opacityScale = volumeOpacity; });
        scene.setVisible(volume, showVolume);
        for (const Entity e : translucent)
            scene.patchComponent<MaterialComponent>(e, [&](MaterialComponent& m) { m.opacity = meshOpacity; });
        CsgComponent c = baseCsg;
        scene.addComponent<CsgComponent>(csgBase, c);
        RenderPropertiesComponent props;
        props.opacity = csgOpacity;
        scene.addComponent<RenderPropertiesComponent>(csgBase, props);
        scene.setLocalTransform(csgBase, Transform::fromTranslation(kCsgCentre));
        scene.setLocalTransform(csgCut, Transform::fromTranslation({kCsgCentre.x + cutX, kCsgCentre.y, kCsgCentre.z + 22}));
        scene.setLocalTransform(csgPaint, Transform::fromTranslation({kCsgCentre.x - 14, kCsgCentre.y + paintY, kCsgCentre.z - 6}));
    };
    auto applyMode = [&] { app.engine().setTransparency(kModes[std::size_t(mode)], layers, aBufferNodes); };
    write();
    app.frame({0, 0, 40}, 110);

    // --- picking -------------------------------------------------------------------------------------------
    std::vector<std::string> pickLines{"Click the scene to pick."};
    auto pick = [&](Point pixel) {
        PickOptions po;
        po.viewport = app.viewSize();
        po.pixel = pixel;
        auto snapshot = app.engine().extract(scene);
        auto hit = app.engine().pickPoint(snapshot, app.camera(), po);
        pickLines.clear();
        if (!hit) {
            pickLines.push_back("pick failed: " + hit.error().message);
            return;
        }
        if (!hit.value() || hit.value()->entity == marker) {
            pickLines.push_back("nothing under the cursor");
            return;
        }
        const PickHit& h = *hit.value();
        scene.setLocalTransform(marker, Transform::fromTranslation(h.position));
        pickLines.push_back(std::string("surface: ") + surfaceName(h.surface));
        pickLines.push_back("entity: " + std::string(scene.name(h.entity)));
        if (!h.tool.isNull())
            pickLines.push_back("tool: " + std::string(scene.name(h.tool)));
        pickLines.push_back("point: " + fmt(h.position));
        if (h.hasNormal)
            pickLines.push_back("normal: " + fmt(h.normal));
        if (const auto sc = pickSurfaceCoordinates(h, *snapshot, &app.engine().meshProvider()); sc && sc->hasMesh) {
            char b[160];
            std::snprintf(b, sizeof b, "triangle %u  (%.2f, %.2f, %.2f)", sc->triangle, sc->barycentric.x, sc->barycentric.y,
                          sc->barycentric.z);
            pickLines.push_back(b);
            pickLines.push_back("nearest vertex " + std::to_string(sc->nearestVertex) + " at " + fmt(sc->nearestVertexPosition));
            if (sc->triangleDistance > 1e-3) {
                std::snprintf(b, sizeof b, "%.2f mm off the base mesh (cut face)", sc->triangleDistance);
                pickLines.push_back(b);
            }
        }
    };

    app.setHelp("drag: orbit  right-drag: pan  wheel: zoom  click: pick  Tab: mode  [ ]: layers  V: volume  +/-: opacity  "
                "Left/Right: cut tool  Up/Down: paint tool  F: frame");
    Callbacks cb;
    cb.onUi = [&](Ui& ui) {
        bool changed = false;
        if (ui.collapsingHeader("Transparency")) {
            if (ui.combo("##mode", mode, modeNames))
                applyMode();
            ui.beginDisabled(mode != 2);
            ui.text("Peel layers");
            if (ui.sliderInt("##layers", layers, 1, 8))
                applyMode();
            ui.endDisabled();
            ui.beginDisabled(mode != 3);
            ui.text("A-buffer nodes per pixel");
            if (ui.sliderInt("##nodes", aBufferNodes, 1, 32))
                applyMode();
            ui.endDisabled();
            ui.textWrapped(mode == 0   ? "Sorted: each volume or CSG result is one object in the back-to-front order."
                           : mode == 1 ? "Weighted blended: order independent, an approximation."
                           : mode == 2 ? "Depth peeling: exact per pixel for the first layers; the volume is "
                                         "composited between the peeled mesh layers."
                                       : "A-buffer: every translucent fragment is stored in a per-pixel list and sorted; "
                                         "the volume is cut at the meshes inside it. No layer limit.");
            if (app.engine().effectiveTransparency() != kModes[std::size_t(mode)])
                ui.textColored(1.0f, 0.5f, 0.3f, std::string("Unavailable here, drawing ") +
                                                     toString(app.engine().effectiveTransparency()));
            if (mode == 3) {
                const ABufferStats st = app.engine().aBufferStats();
                char b[160];
                std::snprintf(b, sizeof b, "%u / %u fragments (%.0f MiB)", st.fragments, st.capacity,
                              double(st.bytes) / (1024.0 * 1024.0));
                ui.text(b);
                if (st.droppedFragments || st.truncatedPixels) {
                    std::snprintf(b, sizeof b, "overflow: %u dropped, %u pixels truncated", st.droppedFragments,
                                  st.truncatedPixels);
                    ui.textColored(1.0f, 0.4f, 0.3f, b);
                }
            }
        }
        if (ui.collapsingHeader("Scene")) {
            changed |= ui.checkbox("Volume", showVolume);
            ui.text("Volume opacity");
            changed |= ui.slider("##vop", volumeOpacity, 0.0f, 3.0f);
            ui.text("Translucent meshes");
            changed |= ui.slider("##mop", meshOpacity, 0.05f, 1.0f);
            ui.text("CSG base opacity");
            changed |= ui.slider("##cop", csgOpacity, 0.1f, 1.0f);
            ui.text("CSG cut tool x");
            changed |= ui.slider("##cutx", cutX, -20.0f, 20.0f, "%.1f");
            ui.text("CSG paint tool y");
            changed |= ui.slider("##painty", paintY, -20.0f, 20.0f, "%.1f");
            if (ui.button("Frame"))
                app.frame({0, 0, 40}, 110);
        }
        if (ui.collapsingHeader("Pick")) {
            for (const auto& l : pickLines)
                ui.textWrapped(l);
        }
        if (changed)
            write();
    };
    cb.onClick = [&](Point pixel, int button) {
        if (button == GLFW_MOUSE_BUTTON_LEFT) {
            pick(pixel);
            std::printf("%s\n", pickLines.front().c_str());
        }
    };
    cb.onKey = [&](int key) {
        switch (key) {
        case GLFW_KEY_TAB: mode = (mode + 1) % 4; applyMode(); return;
        case GLFW_KEY_LEFT_BRACKET:
            if (mode == 3)
                aBufferNodes = std::max(aBufferNodes / 2, 1);
            else
                layers = std::max(layers - 1, 1);
            applyMode();
            return;
        case GLFW_KEY_RIGHT_BRACKET:
            if (mode == 3)
                aBufferNodes = std::min(aBufferNodes * 2, 32);
            else
                layers = std::min(layers + 1, 8);
            applyMode();
            return;
        case GLFW_KEY_V: showVolume = !showVolume; break;
        case GLFW_KEY_EQUAL: case GLFW_KEY_KP_ADD: meshOpacity = std::min(meshOpacity + 0.1f, 1.0f); break;
        case GLFW_KEY_MINUS: case GLFW_KEY_KP_SUBTRACT: meshOpacity = std::max(meshOpacity - 0.1f, 0.05f); break;
        case GLFW_KEY_LEFT: cutX = std::max(cutX - 4.0f, -20.0f); break;
        case GLFW_KEY_RIGHT: cutX = std::min(cutX + 4.0f, 20.0f); break;
        case GLFW_KEY_DOWN: paintY = std::max(paintY - 4.0f, -20.0f); break;
        case GLFW_KEY_UP: paintY = std::min(paintY + 4.0f, 20.0f); break;
        case GLFW_KEY_F: app.frame({0, 0, 40}, 110); return;
        default: return;
        }
        write();
    };
    return app.run(std::move(cb));
}
