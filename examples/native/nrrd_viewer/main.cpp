// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Native counterpart of the Qt Quick NRRD viewer: loads a volume (examples/assets/sample_volume.nrrd or the
// file given as argument) and shows it as a 3D view (direct volume rendering or MIP) and as axial, coronal and
// sagittal slices with a shared crosshair. The Qt version tiles the four views; the native framework has one
// 3D view, so the view selector (combo / Tab) switches that one view between 3D and the three slice planes.
// The window/level, the render mode, the transfer-function preset, gradient shading, the crosshair and the
// slice positions are all controls of the panel. In a slice view the mouse wheel scrolls the slice.
// GLFW-only mode: Tab view, M DVR/MIP, P preset, S shading, C crosshair, [ ] level, - = width,
// Up/Down scroll the slice, R reset.
// Usage: mvx_native_nrrd_viewer [volume.nrrd | volume.nii | volume.nii.gz | dicom-directory]
// Despite its name the viewer opens NRRD, NIfTI and DICOM (see examples/common/VolumeFile.hpp).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/volume/LineOverlay.hpp>
#include <mvx/volume/VolumeItem.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

#include <GLFW/glfw3.h>

#include "NativeApp.hpp"
#include "VolumeFile.hpp"

using namespace mvx;
using namespace mvx::examples;

namespace {

struct Anatomy {
    Vec3 left, anterior, superior;
};
Anatomy anatomyOf(PatientFrame f)
{
    return f == PatientFrame::LPS ? Anatomy{{1, 0, 0}, {0, -1, 0}, {0, 0, 1}}
                                  : Anatomy{{-1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
}

// DVR looks: a window in physical units and colour/opacity points given as values in the same units.
struct Look {
    const char* name;
    WindowLevel window;
    struct Stop {
        double value;
        Vec4f color;
    };
    std::vector<Stop> stops;
};

const std::vector<Look>& looks()
{
    static const std::vector<Look> all = {
        {"Bone (CT)",
         {1800, 150},
         {{-750, {0, 0, 0, 0}},
          {-66, {0.5f, 0.3f, 0.2f, 0.0f}},
          {114, {0.9f, 0.6f, 0.45f, 0.02f}},
          {366, {0.9f, 0.6f, 0.45f, 0.02f}},
          {438, {1, 0.95f, 0.85f, 0.5f}},
          {1050, {1, 1, 1, 1}}}},
        {"Soft tissue (CT)",
         {600, 100},
         {{-200, {0, 0, 0, 0}},
          {-80, {0.8f, 0.6f, 0.4f, 0.0f}},
          {-30, {0.9f, 0.75f, 0.45f, 0.01f}},
          {20, {0.8f, 0.4f, 0.35f, 0.02f}},
          {70, {0.9f, 0.5f, 0.45f, 0.04f}},
          {150, {1, 0.85f, 0.75f, 0.12f}},
          {400, {1, 1, 1, 0.3f}}}},
        {"Lung (CT)",
         {1200, -600},
         {{-1200, {0, 0, 0, 0}},
          {-950, {0.2f, 0.3f, 0.6f, 0.0f}},
          {-850, {0.45f, 0.6f, 0.95f, 0.01f}},
          {-600, {0.8f, 0.9f, 1, 0.02f}},
          {-300, {1, 1, 1, 0.06f}},
          {0, {1, 1, 1, 0.2f}}}},
    };
    return all;
}

TransferFunction transferFor(const Look& look)
{
    std::vector<TransferFunctionPoint> points;
    double last = -1.0;
    for (const auto& s : look.stops) {
        const double pos = std::clamp((s.value - look.window.low()) / look.window.window, 0.0, 1.0);
        if (pos > last) {
            points.push_back({pos, s.color});
            last = pos;
        }
    }
    return TransferFunction(std::move(points));
}

Vec4f planeColor(int plane)
{
    constexpr Vec4f colors[3] = {{0.2f, 0.45f, 1.0f, 0.9f}, {0.2f, 0.9f, 0.3f, 0.9f}, {1.0f, 0.25f, 0.2f, 0.9f}};
    return colors[plane];
}

double projectedExtent(const VolumeGeometry& g, const Vec3& axis)
{
    const Vec3 e = g.extentMm();
    const double ext[3] = {e.x, e.y, e.z};
    double sum = 0;
    for (std::size_t k = 0; k < 3; ++k)
        sum += std::abs(dot(g.direction[k], axis)) * ext[k];
    return sum;
}

const char* voxelTypeName(VoxelType t)
{
    switch (t) {
    case VoxelType::UInt8: return "uint8";
    case VoxelType::Int16: return "int16";
    case VoxelType::UInt16: return "uint16";
    case VoxelType::Float32: return "float32";
    }
    return "?";
}

constexpr const char* kPlaneNames[3] = {"Axial", "Coronal", "Sagittal"};
constexpr int kFirstSliceLayer = 8;   // slice views use layers 8..10, the 3D volume layer 0

struct PlaneState {
    int voxelAxis = 0;      // voxel axis (0 = i, 1 = j, 2 = k) the slices of this plane step along
    bool reversed = false;  // slider increases against the voxel index
    int count = 1;
    int slider = 0;
    Entity slice, lines;
};

/// Application glue of the viewer (the counterpart of the Qt Quick VolumeController).
class Viewer {
public:
    Viewer(NativeApp& app, std::shared_ptr<VolumeLibrary> library) : m_app(app), m_library(std::move(library)) {}

    bool load(const std::string& path)
    {
        auto loaded = loadVolumeFile(path);
        if (!loaded) {
            m_error = path + ": " + loaded.error().message;
            return false;
        }
        m_volume = loaded.value().volume;
        auto h = m_library->add(m_volume);
        if (!h) {
            m_error = h.error().message;
            m_volume.reset();
            return false;
        }
        m_handle = h.value();

        const VolumeGeometry& g = m_volume->geometry();
        char buf[256];
        std::snprintf(buf, sizeof buf, "%d x %d x %d voxels, %.4g x %.4g x %.4g mm, %s, %.6g .. %.6g", int(g.dims[0]),
                      int(g.dims[1]), int(g.dims[2]), g.spacing.x, g.spacing.y, g.spacing.z, voxelTypeName(m_volume->type()),
                      m_volume->minValue(), m_volume->maxValue());
        m_info = loaded.value().format + ": " + buf;
        if (!loaded.value().note.empty())
            m_info += "\n(" + loaded.value().note + ")";
        updateGeometryState();
        m_window = defaultWindow();
        populate();
        return true;
    }

    [[nodiscard]] bool loaded() const { return m_volume != nullptr; }
    [[nodiscard]] const std::string& error() const { return m_error; }
    [[nodiscard]] const std::string& info() const { return m_info; }
    [[nodiscard]] double minValue() const { return m_volume ? m_volume->minValue() : 0.0; }
    [[nodiscard]] double maxValue() const { return m_volume ? m_volume->maxValue() : 1.0; }

    // -- state accessors used by the UI -------------------------------------------------------------
    int view = 0;                    // 0 = 3D, 1..3 = axial / coronal / sagittal
    int mode = 0;                    // 0 = DVR, 1 = MIP
    int preset = 0;
    bool shaded = true;
    bool crosshair = true;
    [[nodiscard]] WindowLevel window() const { return m_window; }
    [[nodiscard]] const PlaneState& plane(int i) const { return m_planes[std::size_t(i)]; }

    static std::vector<std::string> presetNames()
    {
        std::vector<std::string> n;
        for (const Look& l : looks())
            n.emplace_back(l.name);
        return n;
    }

    void setWindowWidth(double w)
    {
        m_window.window = std::max(w, 1.0);
        applySlices();
        applyLook();
    }
    void setWindowLevel(double l)
    {
        m_window.level = l;
        applySlices();
        applyLook();
    }
    void setSliceIndex(int p, int slider)
    {
        if (!m_volume)
            return;
        PlaneState& s = m_planes[std::size_t(p)];
        slider = std::clamp(slider, 0, s.count - 1);
        if (slider == s.slider)
            return;
        s.slider = slider;
        applySlices();
    }

    /// Re-applies the look-related state after one of the public fields changed.
    void refreshLook() { applyLook(); }
    void refreshCrosshair() { applySlices(); }

    void reset()
    {
        if (!m_volume)
            return;
        for (PlaneState& p : m_planes)
            p.slider = p.count / 2;
        m_window = defaultWindow();
        applySlices();
        applyLook();
        frame3d();
        if (view != 0)
            pinOrbit();
        applyView();
    }

    /// Makes the app camera show `view`: the perspective orbit for 3D, an orthographic camera for a plane.
    void applyView()
    {
        if (!m_volume)
            return;
        if (view == 0) {
            m_app.setCameraComponent(m_camera3d);
            m_app.orbit().apply(m_app.scene(), m_app.camera());
            return;
        }
        m_settle = 3;
        const int plane = view - 1;
        const VolumeGeometry& g = m_volume->geometry();
        const Anatomy a = anatomyOf(g.frame);
        const Vec3 patientRight = -a.left;
        Vec3 right, up, forward;
        switch (plane) {
        case 0: right = a.left; up = a.anterior; forward = a.superior; break;           // axial, from the feet
        case 1: right = a.left; up = a.superior; forward = -a.anterior; break;          // coronal, from the front
        default: right = cross(patientRight, a.superior); up = a.superior; forward = patientRight; break; // sagittal
        }
        const double diagonal = length(g.extentMm());
        const Vec3 center = g.centerPatient();
        const Size vs = m_app.viewSize();
        const double aspect = std::max(double(vs.width()) / std::max(vs.height(), 1), 1e-3);

        CameraComponent cam;
        cam.projection = CameraComponent::Projection::Orthographic;
        cam.orthoHeight = std::max(projectedExtent(g, up), projectedExtent(g, right) / aspect) * 1.04;
        cam.nearPlane = 1.0;
        cam.farPlane = diagonal * 3.0 + 10.0;
        m_app.setCameraComponent(cam);
        if (const auto world = inverse(lookAt(center - forward * diagonal, center, up)))
            if (const auto t = decompose(*world))
                m_app.scene().setLocalTransform(m_app.camera(), *t);
    }

    void setView(int v)
    {
        v = ((v % 4) + 4) % 4;
        if (v == view)
            return;
        if (view == 0)
            pinOrbit();   // the 3D orbit is held (see update()) while a slice is shown
        view = v;
        applyView();
    }

    /// Called every frame before rendering: in a slice view the orbit controls are turned into
    /// slice scrolling (wheel) and the orbit is held at the 3D state.
    void update()
    {
        if (view == 0 || !m_volume)
            return;
        // NativeApp writes the orbit to the camera on the first frame (and whenever the orbit changed), after
        // this callback; so the slice camera is re-applied for a few frames after a view change.
        if (m_settle > 0) {
            --m_settle;
            applyView();
        }
        OrbitCamera& o = m_app.orbit();
        if (o.distance() != m_pinned.distance) {
            const int plane = view - 1;
            setSliceIndex(plane, m_planes[std::size_t(plane)].slider + (o.distance() < m_pinned.distance ? 1 : -1));
        }
        o.setAzimuth(m_pinned.azimuth);
        o.setElevation(m_pinned.elevation);
        o.setDistance(m_pinned.distance);
        o.setTarget(m_pinned.target);
    }

    [[nodiscard]] std::uint32_t layerMask() const
    {
        return view == 0 ? 1u : 1u << (kFirstSliceLayer + view - 1);
    }

    void onViewResized()
    {
        if (view != 0)
            applyView();
    }

    void frame3d()
    {
        if (!m_volume)
            return;
        const VolumeGeometry& g = m_volume->geometry();
        // from the front of the patient: anterior is -Y in LPS and +Y in RAS
        m_app.orbit().setAzimuth(g.frame == PatientFrame::LPS ? -90.0 : 90.0);
        m_app.orbit().setElevation(8.0);
        m_app.frame(g.centerPatient(), length(g.extentMm()) * 0.35);
        m_camera3d = m_app.cameraComponent();
    }

    [[nodiscard]] std::string viewTitle() const
    {
        if (view == 0)
            return std::string("3D (") + (mode == 0 ? "DVR" : "MIP") + ")";
        const PlaneState& p = m_planes[std::size_t(view - 1)];
        return std::string(kPlaneNames[view - 1]) + "  " + std::to_string(p.slider + 1) + " / " + std::to_string(p.count);
    }

private:
    void pinOrbit()
    {
        const OrbitCamera& o = m_app.orbit();
        m_pinned = {o.azimuth(), o.elevation(), o.distance(), o.target()};
    }

    [[nodiscard]] WindowLevel defaultWindow() const
    {
        // A CT in Hounsfield units opens in the soft-tissue window, anything else in its full range.
        return (m_volume->minValue() < -500 && m_volume->maxValue() > 500)
                   ? WindowLevel::softTissue()
                   : WindowLevel::fromRange(m_volume->minValue(), m_volume->maxValue());
    }

    // Assigns the three anatomical planes to the voxel axes: the permutation whose axes best match
    // superior / anterior / left (for the usual axis-aligned scans this is exact).
    void updateGeometryState()
    {
        const VolumeGeometry& g = m_volume->geometry();
        const Anatomy a = anatomyOf(g.frame);
        const Vec3 wanted[3] = {a.superior, a.anterior, a.left};
        std::array<int, 3> perm{0, 1, 2}, best = perm;
        double bestScore = -1;
        do {
            double score = 0;
            for (int p = 0; p < 3; ++p)
                score += std::abs(dot(g.direction[std::size_t(perm[std::size_t(p)])], wanted[p]));
            if (score > bestScore) {
                bestScore = score;
                best = perm;
            }
        } while (std::next_permutation(perm.begin(), perm.end()));

        for (int p = 0; p < 3; ++p) {
            PlaneState& s = m_planes[std::size_t(p)];
            s.voxelAxis = best[std::size_t(p)];
            s.reversed = dot(g.direction[std::size_t(s.voxelAxis)], wanted[p]) < 0;
            s.count = int(g.dims[std::size_t(s.voxelAxis)]);
            s.slider = s.count / 2;
        }
    }

    [[nodiscard]] int voxelIndex(const PlaneState& p) const { return p.reversed ? p.count - 1 - p.slider : p.slider; }

    [[nodiscard]] Vec3 crosshairPatient() const
    {
        Vec3 idx{0, 0, 0};
        for (const PlaneState& p : m_planes)
            (p.voxelAxis == 0 ? idx.x : p.voxelAxis == 1 ? idx.y : idx.z) = voxelIndex(p);
        return m_volume->geometry().voxelToPatient(idx);
    }

    [[nodiscard]] Vec3 planeNormal(int plane) const
    {
        const PlaneState& p = m_planes[std::size_t(plane)];
        const Vec3 d = m_volume->geometry().direction[std::size_t(p.voxelAxis)];
        return p.reversed ? -d : d;
    }

    void populate()
    {
        Scene& scene = m_app.scene();
        m_volumeEntity = scene.createEntity("Volume");
        VolumeComponent vc;
        vc.volume = m_handle;
        scene.addComponent<VolumeComponent>(m_volumeEntity, vc);
        for (int i = 0; i < 3; ++i) {
            PlaneState& p = m_planes[std::size_t(i)];
            const std::uint32_t mask = 1u << (kFirstSliceLayer + i);
            p.slice = scene.createEntity("Slice");
            VolumeComponent sc;
            sc.volume = m_handle;
            sc.mode = VolumeRenderMode::Slice;
            sc.transferFunction = TransferFunction::opaqueGrayscale();
            scene.addComponent<VolumeComponent>(p.slice, sc);
            scene.addComponent<RenderLayerComponent>(p.slice, RenderLayerComponent{mask});
            p.lines = scene.createEntity("Crosshair");
            scene.addComponent<LineOverlayComponent>(p.lines, LineOverlayComponent{});
            scene.addComponent<RenderLayerComponent>(p.lines, RenderLayerComponent{mask});
        }
        frame3d();
        applySlices();
        applyLook();
    }

    void applySlices()
    {
        if (!m_volume)
            return;
        const double diagonal = length(m_volume->geometry().extentMm());
        const Vec3 c = crosshairPatient();
        const std::array<Vec3, 3> normals{planeNormal(0), planeNormal(1), planeNormal(2)};
        Scene& scene = m_app.scene();
        for (int i = 0; i < 3; ++i) {
            PlaneState& p = m_planes[std::size_t(i)];
            scene.patchComponent<VolumeComponent>(p.slice, [&](VolumeComponent& vc) {
                vc.slice = {c, normals[std::size_t(i)]};
                vc.window = m_window;
            });
            scene.patchComponent<LineOverlayComponent>(p.lines, [&](LineOverlayComponent& lines) {
                lines.segments.clear();
                lines.widthPixels = 1.5f;
                if (!crosshair)
                    return;
                // the other two planes cut this one along a line through the crosshair
                for (int j = 0; j < 3; ++j) {
                    if (j == i)
                        continue;
                    const Vec3 dir = normalized(cross(normals[std::size_t(i)], normals[std::size_t(j)]));
                    lines.segments.push_back({c - dir * diagonal, c + dir * diagonal, planeColor(j)});
                }
            });
        }
    }

    void applyLook()
    {
        if (!m_volume)
            return;
        const Look& look = looks()[std::size_t(std::clamp(preset, 0, int(looks().size()) - 1))];
        m_app.scene().patchComponent<VolumeComponent>(m_volumeEntity, [&](VolumeComponent& vc) {
            if (mode == 1) {
                vc.mode = VolumeRenderMode::Mip;
                vc.window = m_window;
                vc.transferFunction = TransferFunction::opaqueGrayscale();
                vc.shaded = false;
            } else {
                vc.mode = VolumeRenderMode::Dvr;
                vc.window = look.window;
                vc.transferFunction = transferFor(look);
                vc.shaded = shaded;
            }
        });
    }

    struct Pinned {
        double azimuth = 0, elevation = 0, distance = 0;
        Vec3 target;
    };

    NativeApp& m_app;
    std::shared_ptr<VolumeLibrary> m_library;
    std::shared_ptr<const ImageVolume> m_volume;
    VolumeHandle m_handle;
    std::string m_error, m_info;
    std::array<PlaneState, 3> m_planes;
    Entity m_volumeEntity;
    WindowLevel m_window = WindowLevel::softTissue();
    CameraComponent m_camera3d;
    Pinned m_pinned;
    int m_settle = 0;
};

} // namespace

int main(int argc, char** argv)
{
    NativeApp app({.title = "MVX volume viewer (NRRD, NIfTI, DICOM)"});
    if (const int rc = app.parseArgs(argc, argv,
                                     "  [volume]   .nrrd, .nii, .nii.gz or a DICOM directory (default: examples/assets/sample_volume.nrrd)");
        rc >= 0)
        return rc;

    auto library = std::make_shared<VolumeLibrary>();
    if (!app.init(EngineConfig{}, [library](EngineBuilder& builder) {
            builder.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor())
                .addExtractor<LineOverlayComponent, LineOverlayItem>(lineOverlayExtractor())
                .addRenderer(std::make_unique<VolumeRenderer>(library))
                .addRenderer(std::make_unique<LineOverlayRenderer>());
        }))
        return 1;

    Viewer viewer(app, library);
    // the sample is NRRD; a loader error (e.g. an unsupported compressed DICOM) is shown in the panel
    const std::string path = app.positional().empty() ? std::string(MVX_EXAMPLE_ASSETS_DIR "/sample_volume.nrrd") : app.positional()[0];
    if (!viewer.load(path))
        std::fprintf(stderr, "load failed: %s\n", viewer.error().c_str());

    const std::vector<std::string> viewNames{"3D", "Axial", "Coronal", "Sagittal"};
    const std::vector<std::string> modeNames{"Direct volume rendering", "Maximum intensity projection"};
    const std::vector<std::string> presets = Viewer::presetNames();
    app.setHelp("Tab: view  M: DVR/MIP  P: preset  S: shading  C: crosshair  [ ]: level  - =: width  Up/Down: slice  R: reset");

    // The look-dependent state changes through one place, whichever way (panel or key) it was edited.
    auto windowStep = [&] { return std::max((viewer.maxValue() - viewer.minValue()) / 50.0, 1.0); };

    Callbacks cb;
    cb.onViewResized = [&](Size) { viewer.onViewResized(); };
    cb.onFrame = [&](double) { viewer.update(); };
    cb.onRenderOptions = [&](RenderOptions& ro) { ro.layerMask = viewer.layerMask(); };
    cb.onKey = [&](int key) {
        if (!viewer.loaded())
            return;
        switch (key) {
        case GLFW_KEY_TAB: viewer.setView(viewer.view + 1); break;
        case GLFW_KEY_M: viewer.mode = 1 - viewer.mode; viewer.refreshLook(); break;
        case GLFW_KEY_P: viewer.preset = (viewer.preset + 1) % int(presets.size()); viewer.refreshLook(); break;
        case GLFW_KEY_S: viewer.shaded = !viewer.shaded; viewer.refreshLook(); break;
        case GLFW_KEY_C: viewer.crosshair = !viewer.crosshair; viewer.refreshCrosshair(); break;
        case GLFW_KEY_LEFT_BRACKET: viewer.setWindowLevel(viewer.window().level - windowStep()); break;
        case GLFW_KEY_RIGHT_BRACKET: viewer.setWindowLevel(viewer.window().level + windowStep()); break;
        case GLFW_KEY_MINUS: viewer.setWindowWidth(viewer.window().window - windowStep()); break;
        case GLFW_KEY_EQUAL: viewer.setWindowWidth(viewer.window().window + windowStep()); break;
        case GLFW_KEY_UP:
        case GLFW_KEY_DOWN:
            if (viewer.view != 0) {
                const int p = viewer.view - 1;
                viewer.setSliceIndex(p, viewer.plane(p).slider + (key == GLFW_KEY_UP ? 1 : -1));
            }
            break;
        case GLFW_KEY_R: viewer.reset(); break;
        default: break;
        }
    };
    cb.onUi = [&](Ui& ui) {
        ui.text("Volume");
        ui.textWrapped(!viewer.error().empty() ? "" : (viewer.loaded() ? viewer.info() : "No volume"));
        if (!viewer.error().empty())
            ui.textColored(1.0f, 0.4f, 0.3f, viewer.error());
        ui.beginDisabled(!viewer.loaded());

        ui.separator();
        ui.text("View");
        int v = viewer.view;
        if (ui.combo("##view", v, viewNames))
            viewer.setView(v);
        ui.text(viewer.viewTitle());

        ui.separator();
        ui.text("Slices");
        if (ui.checkbox("Crosshair", viewer.crosshair))
            viewer.refreshCrosshair();
        for (int p = 0; p < 3; ++p) {
            int s = viewer.plane(p).slider;
            ui.text(std::string(kPlaneNames[p]) + "  " + std::to_string(s + 1) + " / " + std::to_string(viewer.plane(p).count));
            if (ui.sliderInt("##slice" + std::to_string(p), s, 0, std::max(viewer.plane(p).count - 1, 1)))
                viewer.setSliceIndex(p, s);
        }
        const float range = float(std::max(viewer.maxValue() - viewer.minValue(), 2.0));
        float width = float(viewer.window().window), level = float(viewer.window().level);
        ui.text("Window width");
        if (ui.slider("##ww", width, 1.0f, range, "%.0f"))
            viewer.setWindowWidth(width);
        ui.text("Window level");
        if (ui.slider("##wl", level, float(viewer.minValue()), float(viewer.maxValue()), "%.0f"))
            viewer.setWindowLevel(level);

        ui.separator();
        ui.text("3D view");
        if (ui.combo("##mode", viewer.mode, modeNames))
            viewer.refreshLook();
        ui.beginDisabled(viewer.mode != 0);
        if (ui.combo("##preset", viewer.preset, presets))
            viewer.refreshLook();
        if (ui.checkbox("Gradient shading", viewer.shaded))
            viewer.refreshLook();
        ui.endDisabled();

        ui.separator();
        if (ui.button("Reset"))
            viewer.reset();
        ui.endDisabled();
        ui.separator();
        ui.textWrapped("3D: drag orbits, right-drag pans, wheel zooms.\nSlice views: wheel scrolls the slice.");
    };
    return app.run(std::move(cb));
}
