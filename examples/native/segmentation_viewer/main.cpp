// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Segmentation label maps with GPU picking (docs/segmentation_picking.md): axial, coronal and sagittal planes and a
// 3D view of a synthetic CT phantom with labelled structures, laid out side by side under one camera. Hovering
// inspects, clicking a plane selects the label and moves the crosshair, clicking the 3D view selects and moves the
// crosshair to the surface hit. The panel changes colour, visibility, opacity and pickability.
// Keys: Left/Right turn the 3D model, Up/Down scroll the plane under the pointer, B outlines, I image.
//
// `mvx_native_segmentation_viewer report` picks a fixed set of points, prints what they hit and exits.

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <vector>

#include <GLFW/glfw3.h>

#include <mvx/annotation/Annotation.hpp>
#include <mvx/annotation/ViewProjector.hpp>
#include <mvx/picking/PickingSystem.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/segmentation/SegmentationPhantom.hpp>
#include <mvx/segmentation/SegmentationRenderer.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

#include "NativeApp.hpp"

using namespace mvx;
using namespace mvx::examples;

namespace {

constexpr double kPanel = 215.0; ///< mm between panel centres

std::vector<std::string> describe(const PickHit& h)
{
    std::vector<std::string> out;
    char b[160];
    auto line = [&](const char* fmt, auto... args) {
        std::snprintf(b, sizeof b, fmt, args...);
        out.emplace_back(b);
    };
    if (const auto* d = h.as<SegmentationPickDetail>()) {
        line("%s (id %u)", d->labelId ? d->name.c_str() : "background", d->labelId);
        line("patient %.1f %.1f %.1f mm", d->patientPosition.x, d->patientPosition.y, d->patientPosition.z);
        line("label voxel %d %d %d", d->voxelIndex[0], d->voxelIndex[1], d->voxelIndex[2]);
        if (d->sourceVoxelIndex)
            line("CT voxel %d %d %d", (*d->sourceVoxelIndex)[0], (*d->sourceVoxelIndex)[1], (*d->sourceVoxelIndex)[2]);
        if (d->sourceImageValue)
            line("%.0f HU", *d->sourceImageValue);
    } else if (const auto* d = h.as<VolumePickDetail>()) {
        line("background");
        line("patient %.1f %.1f %.1f mm", d->patientPosition.x, d->patientPosition.y, d->patientPosition.z);
        line("CT voxel %d %d %d", d->index[0], d->index[1], d->index[2]);
        line("%.0f HU", d->value);
    }
    return out;
}

struct Plane {
    const char* name;
    Vec3 normal;      ///< patient axis
    Quat orientation; ///< patient -> world, turning the plane towards the camera
    Vec3 centre;      ///< of its panel
    Entity entity{};
};

} // namespace

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX segmentation"});
    if (const int rc = app.parseArgs(argc, argv, "  [report]   pick a fixed set of points, print and exit"); rc >= 0)
        return rc;
    const bool report = !app.positional().empty() && app.positional()[0] == "report";

    auto images = std::make_shared<VolumeLibrary>();
    auto labelMaps = std::make_shared<LabelVolumeLibrary>();
    if (!app.init(EngineConfig{}, [&](EngineBuilder& b) {
            b.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor())
                .addExtractor<SegmentationComponent, SegmentationItem>(segmentationExtractor())
                .addRenderer(std::make_unique<VolumeRenderer>(images))
                .addRenderer(std::make_unique<SegmentationRenderer>(labelMaps, images));
            addAnnotations(b);
        }))
        return 1;
    Scene& scene = app.scene();

    SegmentedPhantomOptions options;
    options.ctSize = 128;
    options.ctSpacingMm = 1.5;
    options.labelSize = 160; // the label map has its own, finer grid
    auto phantom = makeSegmentedPhantom(options);
    if (!phantom) {
        std::fprintf(stderr, "%s\n", phantom.error().message.c_str());
        return 1;
    }
    const VolumeHandle ct = images->add(phantom.value().ct).value();
    const LabelVolumeHandle map = labelMaps->add(phantom.value().labels, phantom.value().table).value();

    // ---- four panels: patient (LPS) planes turned towards a camera looking down -Z ------------------------------
    const Quat fromFeet = quatFromAxisAngle({1, 0, 0}, radians(180));
    const Quat fromFront = quatFromAxisAngle({1, 0, 0}, radians(-90));
    const Quat fromLeft = quatFromAxisAngle({0, 1, 0}, radians(-90)) * fromFront;
    std::array<Plane, 3> planes{{{"Axial", {0, 0, 1}, fromFeet, {-kPanel / 2, kPanel / 2, 0}},
                                 {"Coronal", {0, 1, 0}, fromFront, {kPanel / 2, kPanel / 2, 0}},
                                 {"Sagittal", {1, 0, 0}, fromLeft, {-kPanel / 2, -kPanel / 2, 0}}}};
    const Vec3 spatialCentre{kPanel / 2, -kPanel / 2, 0};

    Vec3 crosshair{-30, -10, 15};
    bool outlines = false, showImage = true;
    float overlay = 0.7f;
    std::uint32_t selected = 0;
    double yaw = 25;

    for (Plane& p : planes) {
        p.entity = scene.createEntity(p.name); // the image and its labels on one entity: they share one transform
        VolumeComponent v;
        v.volume = ct;
        v.mode = VolumeRenderMode::Slice;
        v.window = WindowLevel::softTissue();
        v.transferFunction = TransferFunction::opaqueGrayscale();
        scene.addComponent<VolumeComponent>(p.entity, v);
        scene.setLocalTransform(p.entity, Transform{p.centre, p.orientation, {1, 1, 1}});
    }
    const Entity spatial = scene.createEntity("3D");
    const Entity marker = scene.createEntity("Crosshair");

    auto apply = [&] {
        SegmentationComponent c;
        c.labels = map;
        c.sourceVolume = ct;
        c.style = outlines ? SegmentationStyle::Boundary : SegmentationStyle::Filled;
        c.highlightedLabel = selected;
        c.opacity = overlay;
        c.mode = SegmentationViewMode::Slice;
        PointViewComponent points;
        points.showLabels = false;
        points.sizePixels = 8;
        for (const Plane& p : planes) {
            c.slice = {crosshair, p.normal};
            scene.addComponent<SegmentationComponent>(p.entity, c);
            scene.patchComponent<VolumeComponent>(p.entity, [&](VolumeComponent& v) {
                v.slice = c.slice;
                v.opacityScale = showImage ? 1.0f : 0.0f;
            });
            points.points.push_back(
                {transformPoint(scene.getWorldTransform(p.entity), crosshair), {}, {1, 1, 0.2f, 1}});
        }
        c.mode = SegmentationViewMode::Volume;
        c.opacity = 1.0f;
        scene.addComponent<SegmentationComponent>(spatial, c);
        scene.setLocalTransform(
            spatial, Transform{spatialCentre, quatFromAxisAngle({0, 1, 0}, radians(yaw)) * fromFront, {1, 1, 1}});
        points.points.push_back({transformPoint(scene.getWorldTransform(spatial), crosshair), {}, {1, 1, 0.2f, 1}});
        scene.addComponent<PointViewComponent>(marker, points);
    };
    apply();

    // ---- picking ------------------------------------------------------------------------------------------------
    PickingSystem picking(app.engine());
    std::vector<std::string> hovered{"move the mouse over a panel"}, clicked{"-"};
    int hoveredPlane = -1;
    auto requestAt = [&](Point pixel) {
        PickRequest r;
        r.snapshot = app.engine().extract(scene);
        r.camera = app.camera();
        r.options.viewport = app.viewSize();
        r.options.pixel = pixel;
        r.options.query.targets = PickTargets::Segmentation | PickTargets::Volumes;
        return r;
    };
    auto planeOf = [&](Entity e) {
        for (std::size_t i = 0; i < planes.size(); ++i)
            if (planes[i].entity == e)
                return static_cast<int>(i);
        return -1;
    };
    auto patientOf = [](const PickHit& h) -> std::optional<Vec3> {
        if (const auto* d = h.as<SegmentationPickDetail>())
            return d->patientPosition;
        if (const auto* d = h.as<VolumePickDetail>())
            return d->patientPosition;
        return std::nullopt;
    };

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
            const PickHit* h = result.nearest();
            hovered = h ? describe(*h) : std::vector<std::string>{"nothing"};
            hoveredPlane = h ? planeOf(h->entity) : -1;
        });
    };
    cb.onClick = [&](Point pixel, int button) {
        if (button != GLFW_MOUSE_BUTTON_LEFT)
            return;
        (void)picking.request(requestAt(pixel), [&](const PickResult& result) {
            const PickHit* h = result.nearest();
            if (!h)
                return;
            const auto* d = h->as<SegmentationPickDetail>();
            selected = d ? d->labelId : 0;
            clicked = describe(*h);
            if (const auto p = patientOf(*h))
                crosshair = *p;
            apply();
        });
    };
    auto scrollPlane = [&](int steps) {
        if (hoveredPlane < 0)
            return;
        crosshair = crosshair + planes[std::size_t(hoveredPlane)].normal * (1.5 * steps);
        apply();
    };
    cb.onKey = [&](int key) {
        switch (key) {
        case GLFW_KEY_LEFT: yaw -= 15; apply(); break;
        case GLFW_KEY_RIGHT: yaw += 15; apply(); break;
        case GLFW_KEY_UP: scrollPlane(1); break;
        case GLFW_KEY_DOWN: scrollPlane(-1); break;
        case GLFW_KEY_B: outlines = !outlines; apply(); break;
        case GLFW_KEY_I: showImage = !showImage; apply(); break;
        default: break;
        }
    };

    bool reported = false;
    auto runReport = [&] {
        const auto projector = ViewProjector::fromCamera(scene, app.camera(), app.viewSize());
        if (!projector)
            return;
        const Vec3 liver{-0.34 * 96, -0.10 * 96, 0.10 * 96};
        crosshair = liver;
        apply();
        std::vector<std::pair<std::string, Entity>> targets;
        for (const Plane& p : planes)
            targets.emplace_back(std::string(p.name) + " plane at the liver", p.entity);
        targets.emplace_back("3D view at the liver", spatial);
        for (const auto& [name, entity] : targets) {
            const auto p = projector->project(transformPoint(scene.getWorldTransform(entity), liver));
            if (!p)
                continue;
            (void)picking.request(requestAt(Point(int((*p)[0]), int((*p)[1]))), [name = name](const PickResult& r) {
                std::printf("%s:\n", name.c_str());
                if (const PickHit* h = r.nearest())
                    for (const std::string& text : describe(*h))
                        std::printf("    %s\n", text.c_str());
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
        ui.text("Under the pointer");
        for (const std::string& line : hovered)
            ui.textWrapped("  " + line);
        ui.text("Selected");
        for (const std::string& line : clicked)
            ui.textWrapped("  " + line);
        ui.separator();
        const LabelSnapshot s = labelMaps->snapshot(map);
        bool changed = false;
        for (const SegmentationLabel& listed : s.table->labels()) {
            SegmentationLabel l = listed;
            const std::string id = "##" + std::to_string(l.id);
            if (!ui.collapsingHeader(l.name + id))
                continue;
            std::array<float, 3> rgb{l.color.x, l.color.y, l.color.z};
            bool edited = ui.checkbox("show" + id, l.visible);
            ui.sameLine();
            edited |= ui.checkbox("pick" + id, l.pickable);
            edited |= ui.slider("##opacity" + std::to_string(l.id), l.opacity, 0, 1, "opacity %.2f");
            edited |= ui.colorEdit3("color" + id, rgb);
            if (edited) {
                l.color = {rgb[0], rgb[1], rgb[2]};
                (void)labelMaps->setLabel(map, l);
            }
        }
        ui.separator();
        changed |= ui.checkbox("Outlines only", outlines);
        changed |= ui.checkbox("Show CT", showImage);
        changed |= ui.slider("##overlay", overlay, 0, 1, "overlay %.2f");
        if (changed)
            apply();
        const PickingStats stats = picking.stats();
        char b[160];
        std::snprintf(b, sizeof b, "picks %llu (superseded %llu), GPU %.3f ms, latency %.1f ms",
                      static_cast<unsigned long long>(stats.completed), static_cast<unsigned long long>(stats.superseded),
                      std::max(stats.lastGpuMilliseconds, 0.0), stats.lastLatencyMilliseconds);
        ui.textWrapped(b);
    };

    app.frame({0, 0, 0}, 190);
    app.orbit().setAzimuth(-90); // straight down -Z, +Y up
    app.orbit().setElevation(90);
    app.setHelp("click: select  Left/Right: turn 3D  Up/Down: scroll plane  B: outlines  I: image");
    return app.run(std::move(cb));
}
