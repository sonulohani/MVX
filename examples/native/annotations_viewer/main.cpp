// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// A complete surgical-planning screen built from MVX's visualization primitives (MVX::Annotation), the native
// counterpart of the Qt Quick annotations_viewer. The scene is a right knee (hip, femur and tibia models from
// examples/assets) with
//
//   PointView          CT landmarks (femoral head, epicondyles, tibial plateau, ankle)
//   LineView           femoral and tibial mechanical axes (dashed, extended past their end points)
//   PolylineView       a tibial drill trajectory
//   PlaneView          the distal femoral resection plane (depth and varus/valgus from the panel)
//   ArrowView          a correction direction
//   TextView           a 3D label and two screen-anchored HUD blocks
//   PointCloudView     simulated probe-based mapping of the distal femur (the button digitizes more points)
//   ScalarFieldView    a registration-error heat map: signed distance of the femur to a perturbed copy
//   TransformGizmo     an implant proxy to translate / rotate / scale with the mouse
//   OrientationMarker  anatomical orientation (L/R, A/P, S/I) following the camera
//   MeasurementView    HKA angle, femoral length, epicondylar width - and your own (Measure tool)
//   CrosshairView      a 3D crosshair with slice planes
//
// Mouse: left drag orbits, right drag pans, wheel zooms; drag a gizmo handle to move the implant (the gizmo
// takes the click when the pointer is on one of its handles). Tools: Navigate (default), Landmark (click a
// bone to add a landmark), Measure (click two points on the bones to measure the distance between them).
// GLFW-only mode: G gizmo mode, X space, H heat map, P probe points, T tool, B bones, C clear, F frame.
// Usage: mvx_native_annotations_viewer [directory with the .stl files]

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <mvx/annotation/Annotation.hpp>
#include <mvx/annotation/SurfaceDistance.hpp>
#include <mvx/annotation/TransformGizmo.hpp>
#include <mvx/geometry/MeshIo.hpp>
#include <mvx/scene/Components.hpp>

#include <GLFW/glfw3.h>

#include "KneePlan.hpp"
#include "NativeApp.hpp"

using namespace mvx;
using namespace mvx::examples;

namespace {

namespace fs = std::filesystem;

struct Bone {
    std::string name;
    std::shared_ptr<TriangleMesh> mesh;   // welded, with vertex normals
    MeshHandle handle;
    Entity entity;
};

std::optional<fs::path> findBone(const fs::path& dir, const std::string& token)
{
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec))
        if ((e.path().extension() == ".stl" || e.path().extension() == ".STL") &&
            e.path().filename().string().find(token) != std::string::npos)
            return e.path();
    return std::nullopt;
}

enum Tool { kNavigate = 0, kLandmark = 1, kMeasure = 2 };
// groups the panel can show or hide
enum Group { kLandmarks, kAxes, kTrajectory, kPlane, kArrow, kText, kProbe, kHeat, kImplant, kMarker, kMeasures, kCrosshair, kGroupCount };
const char* kGroupNames[kGroupCount] = {"Landmarks (PointView)",     "Mechanical axes (LineView)",   "Trajectory (PolylineView)",
                                        "Resection plane (PlaneView)", "Correction arrow (ArrowView)", "Labels and HUD (TextView)",
                                        "Probe points (PointCloudView)", "Registration heat map (ScalarFieldView)",
                                        "Implant + gizmo (TransformGizmo)", "Orientation marker", "Measurements (MeasurementView)",
                                        "Crosshair (CrosshairView)"};

} // namespace

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX annotation primitives - surgical planning screen", .width = 1500, .height = 900, .panelWidth = 380});
    if (const int rc = app.parseArgs(argc, argv, "  [directory]   folder with the knee .stl files (default: examples/assets)"); rc >= 0)
        return rc;
    EngineConfig config;
    config.rendering.sampleCount = 4;
    if (!app.init(config, [](EngineBuilder& b) { addAnnotations(b); }))
        return 1;
    Scene& scene = app.scene();

    // ---- bones -----------------------------------------------------------------------------------------
    const fs::path dir = app.positional().empty() ? fs::path(MVX_EXAMPLE_ASSETS_DIR) : fs::path(app.positional()[0]);
    std::vector<Bone> bones;
    for (const char* token : {"Right femur", "Right tibia", "Right hip"}) {
        const auto path = findBone(dir, token);
        if (!path) {
            std::fprintf(stderr, "no model matching '%s' in %s\n", token, dir.string().c_str());
            return 1;
        }
        auto loaded = loadStl(path->string());
        if (!loaded) {
            std::fprintf(stderr, "%s: %s\n", path->string().c_str(), loaded.error().message.c_str());
            return 1;
        }
        Bone b;
        b.name = token;
        b.mesh = std::make_shared<TriangleMesh>(withNormals(loaded.value(), NormalMode::Vertex, 40.0));
        auto added = app.engine().meshLibrary()->add(*b.mesh);
        if (!added)
            return 1;
        b.handle = added.value();
        b.entity = scene.createEntity(b.name);
        scene.addComponent<MeshComponent>(b.entity, MeshComponent{b.handle});
        bones.push_back(std::move(b));
    }
    Bone &femur = bones[0], &tibia = bones[1];
    float boneOpacity = 1.0f;
    auto writeBones = [&] {
        for (const Bone& b : bones) {
            MaterialComponent m;
            m.baseColor = {0.93f, 0.89f, 0.80f, 1.f};
            m.specular = 0.12f;
            m.opacity = boneOpacity;
            scene.addComponent<MaterialComponent>(b.entity, m);
        }
    };
    writeBones();

    const KneeLandmarks knee = analyzeKnee(*femur.mesh, *tibia.mesh, true);
    BoundingSphere all = bones[0].mesh->boundingSphere();
    {
        Aabb box;
        for (const Bone& b : bones) {
            const Aabb bb = b.mesh->bounds();
            box.expand(bb.min);
            box.expand(bb.max);
        }
        all.center = box.center();
        all.radius = length(box.max - box.min) * 0.5;
    }
    const Vec3 kneeFocus = (knee.kneeCenter + knee.plateauCenter) * 0.5;
    auto frameKnee = [&] { app.frame(kneeFocus, 120.0); };
    auto frameLeg = [&] { app.frame(all.center, all.radius * 0.9); };
    frameKnee();
    app.orbit().setAzimuth(-35);   // look at the anterior (-y) side
    app.orbit().setElevation(14);

    // ---- primitives ------------------------------------------------------------------------------------
    std::vector<std::vector<Entity>> groups(kGroupCount);
    bool show[kGroupCount];
    std::fill(std::begin(show), std::end(show), true);
    auto create = [&](Group g, const char* name, auto component) {
        const Entity e = scene.createEntity(name);
        scene.addComponent<decltype(component)>(e, std::move(component));
        groups[g].push_back(e);
        return e;
    };
    auto applyVisibility = [&] {
        for (int g = 0; g < kGroupCount; ++g)
            for (const Entity e : groups[std::size_t(g)])
                scene.setVisible(e, show[g]);
    };

    // landmarks
    {
        PointViewComponent c;
        c.sizePixels = 11.f;
        c.style = PointStyle::Target;
        c.add(knee.femoralHead, "Femoral head");
        c.add(knee.kneeCenter, "Knee centre");
        c.add(knee.medialEpicondyle);
        c.add(knee.lateralEpicondyle);
        c.add(knee.plateauCenter, "Plateau");
        c.add(knee.ankleCenter, "Ankle");
        c.points[0].color = {1.0f, 0.35f, 0.3f, 1.f};
        c.points[5].color = {0.3f, 0.8f, 1.0f, 1.f};
        create(kLandmarks, "Landmarks", std::move(c));
    }
    // axes
    float axisDash = 14.f;
    Entity femurAxis, tibiaAxis;
    {
        LineViewComponent f;
        f.start = knee.femoralHead;
        f.end = knee.kneeCenter;
        f.extendStartMm = 45;
        f.extendEndMm = 25;
        f.color = colors::kYellow;
        f.dashPixels = axisDash;
        f.label = "Femoral mechanical axis";
        femurAxis = create(kAxes, "FemurAxis", f);
        LineViewComponent t;
        t.start = knee.plateauCenter;
        t.end = knee.ankleCenter;
        t.extendStartMm = 25;
        t.extendEndMm = 40;
        t.color = colors::kCyan;
        t.dashPixels = axisDash;
        t.label = "Tibial mechanical axis";
        tibiaAxis = create(kAxes, "TibiaAxis", t);
    }
    // trajectory
    {
        PolylineViewComponent c;
        c.points = tibialTrajectory(knee);
        c.color = {1.0f, 0.55f, 0.15f, 1.f};
        c.widthPixels = 3.f;
        c.showVertices = true;
        c.showDirection = true;
        create(kTrajectory, "Trajectory", std::move(c));
    }
    // resection plane + its label
    float resectionDepth = 9.f, varus = 0.f;
    Entity planeEntity, planeLabel;
    auto writePlane = [&] {
        const ResectionPlane rp = resectionPlane(knee, resectionDepth, varus);
        scene.patchComponent<PlaneViewComponent>(planeEntity, [&](PlaneViewComponent& p) {
            p.center = rp.center;
            p.normal = rp.normal;
        });
        scene.patchComponent<TextViewComponent>(planeLabel, [&](TextViewComponent& t) {
            char buf[96];
            std::snprintf(buf, sizeof buf, "Distal resection %.1f mm\nVarus %.1f\xC2\xB0", resectionDepth, varus);
            t.text = buf;
            t.position = rp.center + Vec3{-62.0, 0.0, 34.0};
        });
    };
    {
        PlaneViewComponent p;
        p.width = 90;
        p.height = 80;
        p.gridLines = 3;
        planeEntity = create(kPlane, "Resection", std::move(p));
        TextViewComponent t;
        t.text = " ";
        t.background = {0.05f, 0.1f, 0.2f, 0.7f};
        t.hAlign = HAlign::Right;
        t.vAlign = VAlign::Middle;
        planeLabel = create(kPlane, "ResectionLabel", std::move(t));
        writePlane();
    }
    // correction arrow
    {
        const double lateral = knee.right ? -1.0 : 1.0;   // +x is the patient's left
        ArrowViewComponent a;
        a.start = knee.kneeCenter + Vec3{lateral * 10.0, -35.0, -40.0};
        a.end = a.start + Vec3{lateral * -1.0, 0.0, 0.0} * 40.0;   // pointing medially
        a.color = colors::kGreen;
        a.label = "Medial shift 2.0 mm";
        create(kArrow, "Arrow", std::move(a));
    }
    // text: a 3D label and two HUD blocks
    Entity hudRight;
    {
        TextViewComponent label;
        label.text = "Tibial entry";
        label.position = knee.tibialEntry;
        label.color = {1.f, 0.8f, 0.5f, 1.f};
        label.offsetX = 10;
        label.offsetY = 14;
        label.background = {0, 0, 0, 0.5f};
        create(kText, "EntryLabel", std::move(label));
        TextViewComponent hud;
        hud.text = "MVX annotation primitives\nRight knee: total knee planning (demo data)";
        hud.screenSpace = true;
        hud.corner = ViewCorner::TopLeft;
        hud.sizePixels = 14.f;
        hud.color = {0.85f, 0.92f, 1.f, 1.f};
        hud.background = {0, 0, 0, 0.45f};
        create(kText, "HudLeft", std::move(hud));
        TextViewComponent hud2;
        hud2.text = " ";
        hud2.screenSpace = true;
        hud2.corner = ViewCorner::TopRight;
        hud2.sizePixels = 14.f;
        hud2.background = {0, 0, 0, 0.45f};
        hudRight = create(kText, "HudRight", std::move(hud2));
    }
    // probe cloud
    Entity cloud;
    unsigned probeSeed = 1;
    int probeCount = 0;
    {
        PointCloudViewComponent c;
        c.colormap = Colormap::Turbo;
        c.sizePixels = 5.f;
        cloud = create(kProbe, "Probe", std::move(c));
    }
    auto digitize = [&](int n) {
        const auto pts = probeSamples(*femur.mesh, knee, n, probeSeed++);
        scene.patchComponent<PointCloudViewComponent>(cloud, [&](PointCloudViewComponent& c) {
            for (const Vec3& p : pts) {
                c.add(p);
                c.scalars.push_back(float(p.z));   // colour by height
            }
            c.rangeMin = 0;
            c.rangeMax = 0;   // auto range from the data
        });
        probeCount += n;
    };
    digitize(120);
    // heat map
    int colormap = 3;   // CoolWarm: signed distance
    float heatRange = 4.f, heatOpacity = 1.f;
    int heatBands = 0;
    std::vector<float> distances;
    Entity heat;
    {
        const TriangleMesh perturbed = registrationDemoSurface(*femur.mesh, knee);
        SurfaceDistanceOptions so;
        so.signedDistance = true;
        distances = surfaceDistances(*femur.mesh, perturbed, so);
    }
    const Colormap maps[] = {Colormap::Jet, Colormap::Viridis, Colormap::Turbo, Colormap::CoolWarm, Colormap::Heat};
    auto writeHeat = [&] {
        scene.patchComponent<ScalarFieldViewComponent>(heat, [&](ScalarFieldViewComponent& c) {
            c.colormap = maps[colormap];
            c.rangeMin = maps[colormap] == Colormap::CoolWarm ? -heatRange : 0.f;
            c.rangeMax = heatRange;
            c.bands = heatBands;
            c.opacity = heatOpacity;
        });
    };
    {
        ScalarFieldViewComponent c;
        c.mesh = femur.mesh;
        c.scalars = distances;
        c.legendTitle = "Registration error";
        heat = create(kHeat, "Heat", std::move(c));
        writeHeat();
        show[kHeat] = false;   // off by default: it replaces the plain femur
    }
    // implant proxy + gizmo
    Entity implant;
    {
        auto added = app.engine().meshLibrary()->add(primitives::makeBox({62, 56, 28}));
        implant = scene.createEntity("Implant");
        scene.addComponent<MeshComponent>(implant, MeshComponent{added.value()});
        MaterialComponent m;
        m.baseColor = {0.2f, 0.75f, 0.7f, 1.f};
        m.opacity = 0.5f;
        m.depthTest = false;   // the proxy sits inside the bone: draw it over the bone so it can be positioned
        scene.addComponent<MaterialComponent>(implant, m);
        scene.setLocalTransform(implant, Transform::fromTranslation(knee.kneeCenter + Vec3{0, 0, -22}));
        groups[kImplant].push_back(implant);
    }
    TransformGizmo gizmo(scene, implant);
    groups[kImplant].push_back(gizmo.visual());
    int gizmoMode = 0, gizmoSpace = 0;
    bool snap = false;
    // orientation marker
    {
        OrientationMarkerComponent m;
        m.corner = ViewCorner::BottomLeft;
        create(kMarker, "Orientation", m);
    }
    // measurements: HKA, femoral length, epicondylar width
    auto distanceView = [&](const char* name, Vec3 a, Vec3 b, Vec4f color, const char* prefix = "") {
        MeasurementViewComponent m;
        m.type = MeasurementType::Distance;
        m.points = {a, b};
        m.color = color;
        m.prefix = prefix;
        return create(kMeasures, name, std::move(m));
    };
    {
        MeasurementViewComponent hka;
        hka.type = MeasurementType::Angle;
        hka.points = {knee.femoralHead, knee.kneeCenter, knee.ankleCenter};
        hka.color = {1.f, 0.9f, 0.2f, 1.f};
        hka.prefix = "HKA ";
        hka.labelSizePixels = 16.f;
        create(kMeasures, "HKA", std::move(hka));
        const Vec3 offset{(knee.right ? -1.0 : 1.0) * 45.0, 0.0, 0.0};   // a dimension line beside the bone
        distanceView("FemurLength", knee.femoralHead + offset, knee.kneeCenter + offset, {0.9f, 0.6f, 1.f, 1.f}, "Femur ");
        distanceView("EpicondylarWidth", knee.medialEpicondyle, knee.lateralEpicondyle, {0.5f, 1.f, 0.7f, 1.f}, "TEA ");
    }
    // crosshair
    float crossPos[3] = {float(knee.kneeCenter.x), float(knee.kneeCenter.y), float(knee.kneeCenter.z)};
    Entity crossEntity;
    {
        const Aabb fb = femur.mesh->bounds();
        CrosshairViewComponent c;
        c.useBounds = true;
        c.boundsMin = {fb.min.x - 15, fb.min.y - 15, fb.min.z + 0};
        c.boundsMax = {fb.max.x + 15, fb.max.y + 15, fb.min.z + 120};
        c.position = knee.kneeCenter;
        c.showPlanes = true;
        c.widthPixels = 1.5f;
        crossEntity = create(kCrosshair, "Crosshair", std::move(c));
        show[kCrosshair] = false;
    }
    applyVisibility();

    // ---- interaction ---------------------------------------------------------------------------------
    int tool = kNavigate;
    std::vector<Entity> userEntities;
    Entity userLandmarks;
    int userLandmarkCount = 0;
    {
        PointViewComponent c;
        c.color = {1.f, 0.9f, 0.1f, 1.f};
        c.style = PointStyle::Cross;
        c.sizePixels = 14.f;
        userLandmarks = scene.createEntity("UserLandmarks");
        scene.addComponent<PointViewComponent>(userLandmarks, c);
    }
    std::optional<Vec3> pendingMeasure;
    int userMeasureCount = 0;
    auto clearUser = [&] {
        for (const Entity e : userEntities)
            (void)scene.destroyEntity(e);
        userEntities.clear();
        scene.patchComponent<PointViewComponent>(userLandmarks, [](PointViewComponent& c) { c.points.clear(); });
        userLandmarkCount = 0;
        userMeasureCount = 0;
        pendingMeasure.reset();
    };
    auto setProbe = [&] {
        scene.patchComponent<PointCloudViewComponent>(cloud, [](PointCloudViewComponent& c) { c.clear(); });
        probeCount = 0;
    };
    auto viewProjector = [&]() { return ViewProjector::fromCamera(scene, app.camera(), app.viewSize()); };
    auto applyGizmo = [&] {
        gizmo.setMode(gizmoMode == 0 ? GizmoMode::Translate : (gizmoMode == 1 ? GizmoMode::Rotate : GizmoMode::Scale));
        gizmo.setSpace(gizmoSpace == 0 ? GizmoSpace::World : GizmoSpace::Local);
        gizmo.setSnap(snap ? 5.0 : 0.0, snap ? 15.0 : 0.0, snap ? 0.1 : 0.0);
    };
    applyGizmo();
    auto resetImplant = [&] {
        scene.setLocalTransform(implant, Transform::fromTranslation(knee.kneeCenter + Vec3{0, 0, -22}));
        gizmo.refresh();
    };
    auto setHeat = [&](bool on) {
        show[kHeat] = on;
        scene.setVisible(femur.entity, !on);   // the heat map replaces the plain femur
        applyVisibility();
    };

    app.setHelp("drag: orbit  right-drag: pan  wheel: zoom  G: gizmo mode  X: space  H: heat map  P: probe  T: tool  B: bones  C: clear  F: frame knee  L: whole leg");

    Callbacks cb;
    cb.onPointerMove = [&](int, Point p) {
        const auto proj = viewProjector();
        if (!proj || !show[kImplant])
            return;
        if (gizmo.dragging())
            gizmo.drag(*proj, p.x(), p.y());
        else
            gizmo.hover(*proj, p.x(), p.y());
    };
    cb.onPointerPress = [&](int, Point p, int button) {
        if (button != GLFW_MOUSE_BUTTON_LEFT || !show[kImplant])
            return false;
        const auto proj = viewProjector();
        return proj && gizmo.beginDrag(*proj, p.x(), p.y());
    };
    cb.onPointerRelease = [&](int, Point, int) { gizmo.endDrag(); };
    cb.onClick = [&](Point pixel, int button) {
        if (button != GLFW_MOUSE_BUTTON_LEFT || tool == kNavigate)
            return;
        PickOptions po;
        po.viewport = app.viewSize();
        po.pixel = pixel;
        auto hit = app.engine().pickPoint(app.engine().extract(scene), app.camera(), po);
        if (!hit || !hit.value())
            return;
        const Vec3 p = hit.value()->position;
        if (tool == kLandmark) {
            ++userLandmarkCount;
            scene.patchComponent<PointViewComponent>(userLandmarks, [&](PointViewComponent& c) {
                c.add(p, "P" + std::to_string(userLandmarkCount));
            });
        } else if (!pendingMeasure) {
            pendingMeasure = p;
        } else {
            MeasurementViewComponent m;
            m.type = MeasurementType::Distance;
            m.points = {*pendingMeasure, p};
            m.color = {1.f, 0.55f, 0.85f, 1.f};
            m.prefix = "D" + std::to_string(++userMeasureCount) + " ";
            const Entity e = scene.createEntity("UserMeasure");
            scene.addComponent<MeasurementViewComponent>(e, m);
            userEntities.push_back(e);
            pendingMeasure.reset();
        }
    };
    cb.onKey = [&](int key) {
        switch (key) {
        case GLFW_KEY_G: gizmoMode = (gizmoMode + 1) % 3; applyGizmo(); break;
        case GLFW_KEY_X: gizmoSpace = 1 - gizmoSpace; applyGizmo(); break;
        case GLFW_KEY_H: setHeat(!show[kHeat]); break;
        case GLFW_KEY_P: digitize(40); break;
        case GLFW_KEY_T: tool = (tool + 1) % 3; break;
        case GLFW_KEY_B: boneOpacity = boneOpacity > 0.9f ? 0.35f : 1.f; writeBones(); break;
        case GLFW_KEY_C: clearUser(); setProbe(); break;
        case GLFW_KEY_L: frameLeg(); break;
        case GLFW_KEY_F: frameKnee(); break;
        default: break;
        }
    };
    cb.onFrame = [&](double) {
        // live readout in the top-right HUD
        const Transform t = scene.getLocalTransform(implant);
        char buf[256];
        const double hka = measurementValue(scene.getComponent<MeasurementViewComponent>(scene.findByName("HKA")))
                               .value_or(0.0);
        std::snprintf(buf, sizeof buf,
                      "HKA %.1f\xC2\xB0   probe points %d\nImplant at (%.1f, %.1f, %.1f) mm\nTool: %s%s", hka, probeCount,
                      t.translation.x, t.translation.y, t.translation.z,
                      tool == kNavigate ? "navigate" : (tool == kLandmark ? "landmark" : "measure"),
                      pendingMeasure ? " (pick the 2nd point)" : "");
        const std::string text = buf;
        const auto* current = scene.tryGetComponent<TextViewComponent>(hudRight);
        if (current && current->text != text)
            scene.patchComponent<TextViewComponent>(hudRight, [&](TextViewComponent& c) { c.text = text; });
    };
    cb.onUi = [&](Ui& ui) {
        // widgets span the panel width, so labels go above them
        auto slider = [&](const char* label, float& v, float lo, float hi, const char* fmt = "%.2f") {
            ui.text(label);
            return ui.slider(std::string("##") + label, v, lo, hi, fmt);
        };
        auto sliderInt = [&](const char* label, int& v, int lo, int hi) {
            ui.text(label);
            return ui.sliderInt(std::string("##") + label, v, lo, hi);
        };
        ui.text("Surgical planning screen");
        ui.textWrapped("Every item below is one MVX visualization primitive. Toggle them, change their parameters and "
                       "drag the gizmo handles in the 3D view.");
        ui.separator();
        ui.text("Tool");
        bool toolChanged = ui.radioButton("Navigate / gizmo", tool, kNavigate);
        ui.sameLine();
        toolChanged |= ui.radioButton("Landmark", tool, kLandmark);
        ui.sameLine();
        toolChanged |= ui.radioButton("Measure", tool, kMeasure);
        if (toolChanged)
            pendingMeasure.reset();
        if (ui.button("Clear landmarks, measurements and probe points")) {
            clearUser();
            setProbe();
        }
        ui.separator();
        if (slider("Bone opacity", boneOpacity, 0.1f, 1.0f))
            writeBones();

        for (int g = 0; g < kGroupCount; ++g) {
            if (ui.checkbox(std::string(kGroupNames[g]) + "##g" + std::to_string(g), show[g])) {
                if (g == kHeat)
                    setHeat(show[kHeat]);
                else
                    applyVisibility();
            }
        }
        ui.separator();

        if (ui.collapsingHeader("Resection plane")) {
            bool changed = slider("Depth (mm)", resectionDepth, 0.f, 20.f, "%.1f");
            changed |= slider("Varus / valgus (deg)", varus, -8.f, 8.f, "%.1f");
            if (changed)
                writePlane();
        }
        if (ui.collapsingHeader("Axes")) {
            if (slider("Dash (px, 0 = solid)", axisDash, 0.f, 30.f, "%.0f")) {
                for (const Entity e : {femurAxis, tibiaAxis})
                    scene.patchComponent<LineViewComponent>(e, [&](LineViewComponent& l) { l.dashPixels = axisDash; });
            }
        }
        if (ui.collapsingHeader("Implant gizmo")) {
            bool changed = ui.radioButton("Translate", gizmoMode, 0);
            ui.sameLine();
            changed |= ui.radioButton("Rotate", gizmoMode, 1);
            ui.sameLine();
            changed |= ui.radioButton("Scale", gizmoMode, 2);
            changed |= ui.radioButton("World axes", gizmoSpace, 0);
            ui.sameLine();
            changed |= ui.radioButton("Local axes", gizmoSpace, 1);
            changed |= ui.checkbox("Snap (5 mm / 15 deg / 0.1)", snap);
            if (changed)
                applyGizmo();
            if (ui.button("Reset implant"))
                resetImplant();
        }
        if (ui.collapsingHeader("Probe points")) {
            ui.text("Points digitized: " + std::to_string(probeCount));
            if (ui.button("Digitize 40 more points"))
                digitize(40);
            ui.sameLine();
            if (ui.button("Clear##probe"))
                setProbe();
        }
        if (ui.collapsingHeader("Heat map")) {
            ui.text("Colormap");
            bool changed = ui.combo("##colormap", colormap, {"Jet", "Viridis", "Turbo", "Cool-warm (signed)", "Heat"});
            changed |= slider("Range (+-mm)", heatRange, 0.5f, 8.f, "%.1f");
            changed |= sliderInt("Bands (0 = smooth)", heatBands, 0, 12);
            changed |= slider("Opacity", heatOpacity, 0.1f, 1.f);
            if (changed)
                writeHeat();
            float mn = 1e9f, mx = -1e9f;
            for (const float d : distances)
                if (std::isfinite(d)) {
                    mn = std::min(mn, d);
                    mx = std::max(mx, d);
                }
            char buf[128];
            std::snprintf(buf, sizeof buf, "Signed distance: mean %.2f, min %.2f, max %.2f mm", mean(distances), mn, mx);
            ui.text(buf);
        }
        if (ui.collapsingHeader("Crosshair")) {
            bool changed = slider("X", crossPos[0], float(knee.kneeCenter.x - 60), float(knee.kneeCenter.x + 60));
            changed |= slider("Y", crossPos[1], float(knee.kneeCenter.y - 60), float(knee.kneeCenter.y + 60));
            changed |= slider("Z", crossPos[2], float(knee.kneeCenter.z - 20), float(knee.kneeCenter.z + 100));
            if (changed)
                scene.patchComponent<CrosshairViewComponent>(crossEntity, [&](CrosshairViewComponent& c) {
                    c.position = {crossPos[0], crossPos[1], crossPos[2]};
                });
        }
        ui.separator();
        if (ui.button("Frame knee"))
            frameKnee();
        ui.sameLine();
        if (ui.button("Frame whole leg"))
            frameLeg();
    };
    return app.run(std::move(cb));
}
