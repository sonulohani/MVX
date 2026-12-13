// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// CrosshairView + CrosshairSync + OrientationMarker + TextView on a volume: the 3D view shows the volume with a
// 3D crosshair (and its three slice planes), the axial / coronal / sagittal views show the slices of an
// MprViewSet. One CrosshairSync keeps everything in step: click or drag in a slice view to move the crosshair,
// use the panel sliders, or scroll (wheel / Up / Down) the current slice view.
// Keys: Tab view  C crosshair  P planes  Up/Down scroll  R reset. Usage: mvx_native_crosshair_mpr [volume.nrrd]

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include <mvx/annotation/Annotation.hpp>
#include <mvx/annotation/CrosshairSync.hpp>
#include <mvx/imaging/NrrdIo.hpp>
#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/volume/LineOverlay.hpp>
#include <mvx/volume/MprViews.hpp>
#include <mvx/volume/VolumeItem.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

#include <GLFW/glfw3.h>

#include "NativeApp.hpp"

using namespace mvx;
using namespace mvx::examples;

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX crosshair + MPR"});
    if (const int rc = app.parseArgs(argc, argv, "  [volume.nrrd]   volume to show (default: examples/assets/sample_volume.nrrd)"); rc >= 0)
        return rc;
    auto library = std::make_shared<VolumeLibrary>();
    if (!app.init(EngineConfig{}, [library](EngineBuilder& b) {
            b.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor())
                .addExtractor<LineOverlayComponent, LineOverlayItem>(lineOverlayExtractor())
                .addRenderer(std::make_unique<VolumeRenderer>(library))
                .addRenderer(std::make_unique<LineOverlayRenderer>());
            addAnnotations(b);
        }))
        return 1;
    Scene& scene = app.scene();

    const std::string path = app.positional().empty() ? std::string(MVX_EXAMPLE_ASSETS_DIR "/sample_volume.nrrd") : app.positional()[0];
    auto loaded = loadNrrd(path);
    if (!loaded) {
        std::fprintf(stderr, "%s: %s\n", path.c_str(), loaded.error().message.c_str());
        return 1;
    }
    std::shared_ptr<const ImageVolume> volume = std::move(loaded).value();
    auto handle = library->add(volume);
    if (!handle)
        return 1;
    const VolumeGeometry& g = volume->geometry();

    // 3D volume (layer 0) and the MPR set (layers 8..10)
    const Entity placement = scene.createEntity("Placement");
    const Entity volumeEntity = scene.createEntity("Volume");
    {
        VolumeComponent vc;
        vc.volume = handle.value();
        scene.addComponent<VolumeComponent>(volumeEntity, vc);
    }
    auto mprResult = MprViewSet::create(scene, placement, handle.value(), volume);
    if (!mprResult) {
        std::fprintf(stderr, "MPR: %s\n", mprResult.error().message.c_str());
        return 1;
    }
    MprViewSet mpr = std::move(mprResult).value();

    // volume box in patient space
    Vec3 lo{1e30, 1e30, 1e30}, hi{-1e30, -1e30, -1e30};
    for (int i = 0; i < 8; ++i) {
        const Vec3 p = g.voxelToPatient({(i & 1) ? double(g.dims[0]) : 0.0, (i & 2) ? double(g.dims[1]) : 0.0, (i & 4) ? double(g.dims[2]) : 0.0});
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    const Vec3 center = (lo + hi) * 0.5;

    // 3D crosshair, orientation marker, labels
    const Entity cross3d = scene.createEntity("Crosshair3D");
    {
        CrosshairViewComponent c;
        c.useBounds = true;
        c.boundsMin = lo;
        c.boundsMax = hi;
        c.position = mpr.crosshair();
        c.showPlanes = true;
        scene.addComponent<CrosshairViewComponent>(cross3d, c);
    }
    {
        OrientationMarkerComponent m;
        m.corner = ViewCorner::BottomLeft;
        scene.addComponent<OrientationMarkerComponent>(scene.createEntity("Marker"), m);
    }
    const Entity hud = scene.createEntity("Hud");
    {
        TextViewComponent t;
        t.text = " ";
        t.screenSpace = true;
        t.corner = ViewCorner::TopLeft;
        t.sizePixels = 14.f;
        t.background = {0, 0, 0, 0.5f};
        scene.addComponent<TextViewComponent>(hud, t);
    }

    // one source of truth for the crosshair
    CrosshairSync sync;
    sync.setBounds(lo, hi);
    sync.setPosition(center);
    mpr.setCrosshair(center);
    sync.connectEntity(scene, cross3d);
    sync.connect([&](const Vec3& p) { mpr.setCrosshair(p); });
    sync.setPosition(center);

    int view = 0;   // 0 = 3D, 1..3 = axial, coronal, sagittal
    bool showCross = true, showPlanes = true;
    const char* names[] = {"3D", "Axial", "Coronal", "Sagittal"};
    app.frame(center, length(hi - lo) * 0.45);
    app.orbit().setAzimuth(g.frame == PatientFrame::LPS ? -90.0 : 90.0);
    app.orbit().setElevation(10.0);
    const CameraComponent camera3d = app.cameraComponent();
    struct Pin { double az, el, dist; Vec3 target; } pin{};
    auto pinOrbit = [&] {
        const OrbitCamera& o = app.orbit();
        pin = {o.azimuth(), o.elevation(), o.distance(), o.target()};
    };
    auto sliceView = [&]() -> const MprView& { return mpr.view(MprAxis(view - 1)); };
    auto copySliceCamera = [&] {
        if (view == 0)
            return;
        const MprView& v = sliceView();
        app.setCameraComponent(scene.getComponent<CameraComponent>(v.camera));
        if (const auto t = decompose(scene.getWorldTransform(v.camera)))
            scene.setLocalTransform(app.camera(), *t);
    };
    auto setView = [&](int v) {
        v = (v % 4 + 4) % 4;
        if (v == view)
            return;
        if (view == 0)
            pinOrbit();
        view = v;
        if (view == 0) {
            app.setCameraComponent(camera3d);
            app.orbit().apply(scene, app.camera());
        } else {
            copySliceCamera();
        }
    };
    auto applyLook = [&] {
        mpr.setCrosshairVisible(showCross);
        scene.patchComponent<CrosshairViewComponent>(cross3d, [&](CrosshairViewComponent& c) {
            c.showPlanes = showPlanes;
            c.axes = showCross ? 7u : 0u;
        });
    };
    auto scrollView = [&](int steps) {
        if (view == 0)
            return;
        const MprAxis axis = MprAxis(view - 1);
        const double step = std::min({g.spacing.x, g.spacing.y, g.spacing.z});
        sync.setPosition(mpr.crosshair() + mpr.normal(axis) * (step * steps));
    };

    auto pixelPress = [&](Point p) {
        if (view == 0)
            return false;
        const Size vs = app.viewSize();
        const Vec3 pos = mpr.patientFromPixel(MprAxis(view - 1), p.x(), p.y(), vs.width(), vs.height());
        // keep the through-plane coordinate: only the in-plane position follows the pointer
        const MprAxis axis = MprAxis(view - 1);
        const Vec3 n = mpr.normal(axis);
        const Vec3 cur = mpr.crosshair();
        sync.setPosition(pos - n * dot(pos - cur, n));
        return true;
    };
    app.setHelp("Tab: view  C: crosshair  P: planes  click/drag in a slice: move crosshair  Up/Down or wheel: scroll  R: reset");

    Callbacks cb;
    cb.onRenderOptions = [&](RenderOptions& ro) { ro.layerMask = view == 0 ? 1u : sliceView().layerMask; };
    cb.onPointerPress = [&](int, Point p, int button) { return button == GLFW_MOUSE_BUTTON_LEFT && pixelPress(p); };
    cb.onPointerMove = [&](int, Point p) {
        static bool dragging = false;
        const bool down = glfwGetMouseButton(app.window(), GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
        if (view != 0 && down && dragging)
            pixelPress(p);
        dragging = down;
    };
    cb.onFrame = [&](double) {
        if (view != 0) {
            OrbitCamera& o = app.orbit();
            if (o.distance() != pin.dist)
                scrollView(o.distance() < pin.dist ? 1 : -1);
            o.setAzimuth(pin.az);
            o.setElevation(pin.el);
            o.setDistance(pin.dist);
            o.setTarget(pin.target);
            copySliceCamera();
        }
        const Vec3 c = mpr.crosshair();
        char buf[160];
        std::snprintf(buf, sizeof buf, "%s view\nCrosshair  %.1f  %.1f  %.1f mm", names[view], c.x, c.y, c.z);
        const std::string text = buf;
        if (scene.getComponent<TextViewComponent>(hud).text != text)
            scene.patchComponent<TextViewComponent>(hud, [&](TextViewComponent& t) { t.text = text; });
    };
    cb.onKey = [&](int key) {
        switch (key) {
        case GLFW_KEY_TAB: setView(view + 1); break;
        case GLFW_KEY_C: showCross = !showCross; applyLook(); break;
        case GLFW_KEY_P: showPlanes = !showPlanes; applyLook(); break;
        case GLFW_KEY_UP: scrollView(1); break;
        case GLFW_KEY_DOWN: scrollView(-1); break;
        case GLFW_KEY_R: sync.setPosition(center); break;
        default: break;
        }
    };
    cb.onUi = [&](Ui& ui) {
        ui.text("View");
        const std::vector<std::string> vn{"3D", "Axial", "Coronal", "Sagittal"};
        int v = view;
        if (ui.combo("##view", v, vn))
            setView(v);
        ui.separator();
        ui.text("Crosshair (patient mm)");
        Vec3 c = mpr.crosshair();
        float p[3] = {float(c.x), float(c.y), float(c.z)};
        const char* axisNames[] = {"X (L)", "Y (P)", "Z (S)"};
        const double mn[] = {lo.x, lo.y, lo.z}, mx[] = {hi.x, hi.y, hi.z};
        bool changed = false;
        for (int i = 0; i < 3; ++i) {
            ui.text(axisNames[i]);
            changed |= ui.slider(std::string("##c") + std::to_string(i), p[i], float(mn[i]), float(mx[i]), "%.1f");
        }
        if (changed)
            sync.setPosition({p[0], p[1], p[2]});
        if (ui.button("Centre"))
            sync.setPosition(center);
        ui.separator();
        bool look = ui.checkbox("Show crosshair", showCross);
        look |= ui.checkbox("Show 3D slice planes", showPlanes);
        if (look)
            applyLook();
        ui.textWrapped("Slice views: left-click or drag to move the crosshair; wheel / Up / Down scrolls.");
    };
    return app.run(std::move(cb));
}
