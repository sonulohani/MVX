// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// GPU picking of everything MVX draws (docs/picking_system.md), hovering asynchronously with
// mvx::PickingSystem. Top row: a mesh (entity, triangle, barycentrics, surface normal), a ray marched CT phantom
// and a CSG result; bottom row: axial, coronal and sagittal slices of the phantom (voxel indices and HU) and a
// transform gizmo. Click places a landmark, right click removes the last one.
//
// `mvx_native_picking_viewer report` picks a fixed set of points, prints what they hit and exits.

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

#include <GLFW/glfw3.h>

#include <mvx/annotation/Annotation.hpp>
#include <mvx/annotation/ViewProjector.hpp>
#include <mvx/csg/CsgComponent.hpp>
#include <mvx/csg/CsgRenderer.hpp>
#include <mvx/imaging/Phantom.hpp>
#include <mvx/picking/PickingSystem.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

#include "NativeApp.hpp"

using namespace mvx;
using namespace mvx::examples;

namespace {

/// The hover visualisation lives on its own layer, which picking leaves out: it must not occlude what it shows.
constexpr std::uint32_t kSceneLayer = 1u, kFeedbackLayer = 2u;

std::string format(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string format(const char* fmt, ...)
{
    char buffer[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof buffer, fmt, args);
    va_end(args);
    return buffer;
}

std::vector<std::string> describe(const Scene& scene, const PickHit& h)
{
    static constexpr const char* kSurfaces[] = {"mesh",   "CSG surface", "CSG cut face", "CSG paint interior",
                                                "volume", "slice",       "annotation",   "custom"};
    static constexpr const char* kParts[] = {"stroke", "surface", "point", "segment", "gizmo handle"};
    std::vector<std::string> out;
    out.push_back(std::string(scene.name(h.entity)) + " (" + kSurfaces[static_cast<int>(h.surface)] + ")");
    out.push_back(format("world %.1f %.1f %.1f, distance %.1f", h.position.x, h.position.y, h.position.z, h.distance));
    if (h.hasNormal)
        out.push_back(format("normal %.2f %.2f %.2f", h.normal.x, h.normal.y, h.normal.z));
    if (const auto* d = h.as<MeshPickDetail>()) {
        out.push_back(format("triangle %u, nearest vertex %u", d->primitive, d->vertex));
        out.push_back(format("barycentric %.2f %.2f %.2f", d->barycentric.x, d->barycentric.y, d->barycentric.z));
    } else if (const auto* d = h.as<VolumePickDetail>()) {
        out.push_back(format("voxel %d %d %d", d->index[0], d->index[1], d->index[2]));
        out.push_back(format("patient %.1f %.1f %.1f mm", d->patientPosition.x, d->patientPosition.y,
                             d->patientPosition.z));
        out.push_back(format("stored %.0f, value %.0f HU", d->storedValue, d->value));
    } else if (const auto* d = h.as<CsgPickDetail>()) {
        static constexpr const char* kClasses[] = {"original", "cut", "painted", "paint interior"};
        out.push_back(std::string(kClasses[static_cast<int>(d->surfaceClass)]) + " surface" +
                      (d->tool.isNull() ? std::string() : ", tool " + std::string(scene.name(d->tool))));
    } else if (const auto* d = h.as<AnnotationPickDetail>()) {
        out.push_back(format("%s %u, %.1f px away", kParts[static_cast<int>(d->part)], d->element,
                             double(d->screenDistance)));
    }
    return out;
}

} // namespace

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX picking"});
    if (const int rc = app.parseArgs(argc, argv, "  [report]   pick a fixed set of points, print and exit"); rc >= 0)
        return rc;
    const bool report = !app.positional().empty() && app.positional()[0] == "report";

    auto meshes = std::make_shared<MeshLibrary>();
    auto volumes = std::make_shared<VolumeLibrary>();
    EngineConfig config;
    if (!app.init(config, [&](EngineBuilder& b) {
            b.setMeshProvider(meshes);
            b.addSceneExtractor(csgSceneExtractor(meshes));
            b.addRenderer<CsgRenderer>();
            b.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor());
            b.addRenderer(std::make_unique<VolumeRenderer>(volumes));
            addAnnotations(b);
            b.setRenderGraph(makeCsgRenderGraph());
        }))
        return 1;
    Scene& scene = app.scene();

    // ---- content ---------------------------------------------------------------------------------------------
    auto addMesh = [&](const char* name, TriangleMesh mesh, const Transform& t, Vec4f color) {
        const Entity e = scene.createEntity(name);
        scene.addComponent<MeshComponent>(e, MeshComponent{meshes->add(std::move(mesh)).value()});
        MaterialComponent m;
        m.baseColor = color;
        scene.addComponent<MaterialComponent>(e, m);
        scene.setLocalTransform(e, t);
        return e;
    };
    // non-uniform scale: normals are transformed by the inverse transpose
    addMesh("Ellipsoid", primitives::makeSphere(28.0, 24, 16), Transform{{-95, 45, 0}, {}, {1.4, 1.0, 1.0}},
            {0.85f, 0.8f, 0.65f, 1});

    auto phantom = makeCtPhantom(64, 1.0);
    if (!phantom) {
        std::fprintf(stderr, "%s\n", phantom.error().message.c_str());
        return 1;
    }
    const VolumeHandle ct = volumes->add(phantom.value()).value();
    auto addVolume = [&](const char* name, VolumeRenderMode mode, const Transform& t, const SlicePlane& slice = {}) {
        const Entity e = scene.createEntity(name);
        VolumeComponent v;
        v.volume = ct;
        v.mode = mode;
        v.slice = slice;
        v.window = mode == VolumeRenderMode::Dvr ? WindowLevel::bone() : WindowLevel::softTissue();
        scene.addComponent<VolumeComponent>(e, v);
        scene.setLocalTransform(e, t);
    };
    const auto& grid = phantom.value()->geometry();
    addVolume("CT volume", VolumeRenderMode::Dvr, Transform::fromTranslation({0, 45, 0}));
    addVolume("Axial slice", VolumeRenderMode::Slice, Transform::fromTranslation({-85, -45, 0}),
              SlicePlane::alongVoxelAxis(grid, 2, 0.5));
    addVolume("Coronal slice", VolumeRenderMode::Slice,
              Transform{{-12, -45, 0}, quatFromAxisAngle({1, 0, 0}, radians(-90)), {1, 1, 1}},
              SlicePlane::alongVoxelAxis(grid, 1, 0.5));
    addVolume("Sagittal slice", VolumeRenderMode::Slice,
              Transform{{61, -45, 0}, quatFromAxisAngle({0, 1, 0}, radians(90)), {1, 1, 1}},
              SlicePlane::alongVoxelAxis(grid, 0, 0.5));

    auto operand = [&](const char* name, CsgRole role, TriangleMesh mesh, Vec3 at, Vec4f color) {
        const Entity e = addMesh(name, std::move(mesh), Transform::fromTranslation(at), color);
        CsgComponent c;
        c.role = role;
        (role == CsgRole::Base ? c.instanceId : c.targetId) = 1;
        c.colorCutFaces = role == CsgRole::Subtract;
        scene.addComponent<CsgComponent>(e, c);
    };
    operand("Block", CsgRole::Base, primitives::makeBox({50, 50, 30}), {95, 45, 0}, {0.7f, 0.75f, 0.85f, 1});
    operand("Drill", CsgRole::Subtract, primitives::makeSphere(14.0, 32, 16), {85, 45, 18}, {0.9f, 0.35f, 0.3f, 1});
    operand("Stamp", CsgRole::Paint, primitives::makeBox({16, 16, 16}), {112, 55, 15}, {0.3f, 0.85f, 0.4f, 1});

    PolylineViewComponent path;
    path.points = {{-130, 5, 0}, {-95, 0, 0}, {-60, 8, 0}};
    path.showVertices = true;
    scene.addComponent<PolylineViewComponent>(scene.createEntity("Path"), path);
    TransformGizmoComponent gizmo;
    gizmo.position = {115, -45, 0};
    gizmo.sizePixels = 70;
    scene.addComponent<TransformGizmoComponent>(scene.createEntity("Gizmo"), gizmo);

    const Entity landmarks = scene.createEntity("Landmarks");
    PointViewComponent marks;
    scene.addComponent<PointViewComponent>(landmarks, marks);

    // ---- hover feedback: normal arrow, triangle with barycentric weights, hit point ---------------------------
    auto feedbackEntity = [&](const char* name) {
        const Entity e = scene.createEntity(name);
        scene.addComponent<RenderLayerComponent>(e, RenderLayerComponent{kFeedbackLayer});
        scene.setVisible(e, false);
        return e;
    };
    const Entity normalArrow = feedbackEntity("Normal"), triangle = feedbackEntity("Triangle"),
                 weights = feedbackEntity("Barycentrics");

    PickingSystem picking(app.engine());
    std::vector<std::string> info{"move the mouse over the scene"};
    std::optional<PickHit> hovered;

    auto showFeedback = [&](const std::optional<PickHit>& hit) {
        scene.setVisible(normalArrow, hit && hit->hasNormal);
        const auto* mesh = hit ? hit->as<MeshPickDetail>() : nullptr;
        scene.setVisible(triangle, mesh != nullptr);
        scene.setVisible(weights, mesh != nullptr);
        if (hit && hit->hasNormal) {
            ArrowViewComponent a;
            a.start = hit->position;
            a.end = hit->position + hit->normal * 18.0;
            scene.addComponent<ArrowViewComponent>(normalArrow, a);
        }
        if (!mesh)
            return;
        const auto data = meshes->mesh(mesh->mesh);
        if (!data || 3 * std::size_t(mesh->primitive) + 2 >= data->indices.size())
            return;
        const Mat4 world = scene.getWorldTransform(hit->entity);
        PolylineViewComponent outline;
        outline.closed = true;
        outline.color = {1, 1, 1, 1};
        PointViewComponent corners;
        corners.showLabels = false;
        const double w[3] = {mesh->barycentric.x, mesh->barycentric.y, mesh->barycentric.z};
        const Vec4f rgb[3] = {{1, 0.2f, 0.2f, 1}, {0.2f, 1, 0.2f, 1}, {0.3f, 0.5f, 1, 1}};
        for (std::size_t k = 0; k < 3; ++k) {
            const Vec3f p = data->positions[data->indices[3 * mesh->primitive + k]];
            outline.points.push_back(transformPoint(world, {p.x, p.y, p.z}));
            // one marker per corner, sized by its barycentric weight
            corners.points.push_back({outline.points.back(), {}, rgb[k]});
        }
        corners.sizePixels = 9;
        corners.points[std::size_t(std::max_element(w, w + 3) - w)].label =
            format("%.2f %.2f %.2f", w[0], w[1], w[2]);
        corners.showLabels = true;
        scene.addComponent<PolylineViewComponent>(triangle, outline);
        scene.addComponent<PointViewComponent>(weights, corners);
    };

    auto requestAt = [&](Point pixel) {
        PickRequest r;
        r.snapshot = app.engine().extract(scene);
        r.camera = app.camera();
        r.options.viewport = app.viewSize();
        r.options.pixel = pixel;
        r.options.layerMask = kSceneLayer;
        return r;
    };

    // ---- interaction -----------------------------------------------------------------------------------------
    Callbacks cb;
    Point cursor(-1, -1);
    cb.onPointerMove = [&](int, Point pixel) {
        if (pixel == cursor)
            return;
        cursor = pixel;
        PickRequest r = requestAt(pixel);
        r.coalesceKey = 1; // only the newest position is worth a pick
        (void)picking.request(std::move(r), [&](const PickResult& result) {
            if (result.status != PickStatus::Completed)
                return;
            hovered = result.nearest() && scene.isValid(result.nearest()->entity)
                          ? std::optional<PickHit>(*result.nearest())
                          : std::nullopt;
            info = hovered ? describe(scene, *hovered) : std::vector<std::string>{"nothing"};
            showFeedback(hovered);
        });
    };
    auto updateLandmarks = [&] { scene.addComponent<PointViewComponent>(landmarks, marks); };
    cb.onClick = [&](Point pixel, int button) {
        if (button == GLFW_MOUSE_BUTTON_RIGHT) {
            if (!marks.points.empty())
                marks.points.pop_back();
            updateLandmarks();
            return;
        }
        PickRequest r = requestAt(pixel);
        r.options.query.targets = PickTargets::Geometry | PickTargets::Volumes; // landmarks go on surfaces
        (void)picking.request(std::move(r), [&](const PickResult& result) {
            if (const PickHit* h = result.nearest()) {
                marks.points.push_back({h->position, std::to_string(marks.points.size() + 1), {}});
                updateLandmarks();
            }
        });
    };

    bool reported = false;
    auto runReport = [&] {
        const auto projector = ViewProjector::fromCamera(scene, app.camera(), app.viewSize());
        if (!projector)
            return;
        const std::pair<const char*, Vec3> targets[] = {
            {"ellipsoid", {-95, 45, 28}},  {"CT volume", {10, 45, 30}},    {"axial slice", {-75, -45, 0}},
            {"coronal slice", {-12, -45, 0}}, {"sagittal slice", {61, -45, 0}}, {"CSG block", {95, 62, 15}},
            {"CSG pocket", {85, 45, 4}},   {"painted", {112, 55, 15}},     {"polyline", {-77.5, 4, 0}},
            {"background", {0, -95, 0}}};
        for (const auto& [name, world] : targets) {
            const auto p = projector->project(world);
            if (!p)
                continue;
            (void)picking.request(requestAt(Point(int((*p)[0]), int((*p)[1]))),
                                  [&scene, name = name](const PickResult& result) {
                                      std::printf("%s:\n", name);
                                      if (const PickHit* h = result.nearest())
                                          for (const std::string& line : describe(scene, *h))
                                              std::printf("    %s\n", line.c_str());
                                      else
                                          std::printf("    nothing\n");
                                  });
        }
        (void)picking.flush();
        std::printf("validation messages: %d\n", int(app.graphics().validationMessageCount()));
        std::fflush(stdout);
    };

    int frames = 0;
    cb.onFrame = [&](double) {
        picking.update(); // answers finished picks and records the queued ones, never waiting for the GPU
        if (report && !reported && ++frames > 3) {
            reported = true;
            runReport();
            glfwSetWindowShouldClose(app.window(), GLFW_TRUE);
        }
    };
    cb.onUi = [&](Ui& ui) {
        for (const std::string& line : info)
            ui.textWrapped(line);
        ui.separator();
        const PickingStats s = picking.stats();
        ui.text(format("picks: %llu (superseded %llu)", static_cast<unsigned long long>(s.completed),
                       static_cast<unsigned long long>(s.superseded)));
        ui.text(format("GPU %.3f ms, latency %.1f ms", s.lastGpuMilliseconds, s.lastLatencyMilliseconds));
        ui.text(format("picking memory %.1f KB", double(s.memoryBytes) / 1024.0));
        ui.separator();
        ui.textWrapped("click: place landmark\nright-click: remove it\ndrag: orbit, right-drag: pan, wheel: zoom");
    };

    app.frame({0, 0, 0}, 125);
    app.orbit().setAzimuth(-90); // look (almost) straight down -Z at the flat layout, +Y up
    app.orbit().setElevation(90);
    app.setHelp("hover: pick  click: landmark  right-click: undo  drag: orbit  wheel: zoom");
    return app.run(std::move(cb));
}
