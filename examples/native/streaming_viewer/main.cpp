// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Native counterpart of the Qt Quick streaming viewer: a volume far larger than the GPU cache is shown
// from a few hundred bricks that are loaded, uploaded and evicted as the camera moves. Zoom in and finer
// bricks stream in where you look.
//
// Usage: mvx_native_streaming_viewer [volume.nrrd] [--dataset 0|1|2] [--cache MB] [--screenshot f.png --frames N]
//   Without a path the synthetic 4096^3 CT phantom is shown; it is generated brick by brick and never exists
//   in memory. GLFW-only mode: Tab dataset, M DVR/MIP, P preset, S shaded, +/- GPU cache, [ ] LOD bias,
//   U uploads per frame, R reset camera.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <mvx/imaging/BrickedVolume.hpp>
#include <mvx/imaging/NrrdIo.hpp>
#include <mvx/volume/StreamedVolume.hpp>
#include <mvx/volume/StreamingVolumeRenderer.hpp>

#include <GLFW/glfw3.h>

#include "NativeApp.hpp"

using namespace mvx;
using namespace mvx::examples;

namespace {

// ---- a CT-like phantom defined by a function: it is evaluated per brick and never stored ------------------

double sq(double v) { return v * v; }

/// Hounsfield units at a position in mm from the centre of the body. The detail is deliberately fine (a
/// 2.5 mm trabecular pattern in the spine, a 7 mm texture in the lungs) so that zooming in shows resolution
/// that coarse bricks do not have.
double phantomHu(double x, double y, double z)
{
    if (sq(x / 150.0) + sq(y / 95.0) + sq(z / 190.0) > 1.0)
        return -1000.0; // air
    double hu = 40.0;   // soft tissue

    for (const double side : {-1.0, 1.0}) { // lungs
        if (sq((x - side * 58.0) / 48.0) + sq((y + 5.0) / 58.0) + sq((z - 45.0) / 95.0) < 1.0)
            hu = -780.0 + 70.0 * std::sin(x * 0.9) * std::sin(y * 0.9) * std::sin(z * 0.9);
    }

    const double q = sq(x / 130.0) + sq(y / 82.0); // ribs: bands around the chest
    if (std::abs(z) < 125.0 && std::abs(std::fmod(std::abs(z) + 14.0, 28.0) - 14.0) < 4.0 &&
        std::abs(std::sqrt(q) - 1.0) < 0.05)
        hu = 620.0;

    if (std::hypot(x, y - 55.0) < 14.0) { // spine with discs
        hu = std::fmod(std::abs(z), 32.0) < 5.0 ? 90.0
                                                  : 350.0 + 250.0 * (0.5 + 0.5 * std::sin(x * 2.5) * std::sin(z * 2.5));
    }

    if (std::hypot(x + 18.0, y - 30.0) < 9.0) // aorta
        hu = 190.0;
    if (std::abs(z) < 150.0 && std::hypot(x - 30.0 * std::cos(z / 25.0), y + 25.0) < 4.5) // a winding vessel
        hu = 260.0;
    return hu;
}

std::shared_ptr<IBrickSource> makePhantom(int dim, double spacing)
{
    BrickedVolumeInfo info;
    info.geometry.dims = {dim, dim, dim};
    info.geometry.spacing = {spacing, spacing, spacing};
    const double o = -(dim - 1) * 0.5 * spacing;
    info.geometry.origin = {o, o, o};
    info.type = VoxelType::Int16;
    info.minValue = -1000;
    info.maxValue = 1000;
    info.brickSize = 64;
    const double centre = (dim - 1) * 0.5;
    auto src = FunctionBrickSource::create(info, [centre, spacing](double i, double j, double k) {
        return phantomHu((i - centre) * spacing, (j - centre) * spacing, (k - centre) * spacing);
    });
    return src ? std::shared_ptr<IBrickSource>(src.value()) : nullptr;
}

// ---- looks: a window in HU and colour/opacity points in HU ----------------------------------------------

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
        // Everything below 150 HU is fully transparent, so whole bricks of tissue and air are never loaded.
        {"Skeleton only",
         {1800, 150},
         {{-750, {0, 0, 0, 0}},
          {150, {0, 0, 0, 0}},
          {250, {0.9f, 0.6f, 0.45f, 0.3f}},
          {438, {1, 0.95f, 0.85f, 0.6f}},
          {1050, {1, 1, 1, 1}}}},
        {"Bone with tissue haze",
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

std::string sizeText(double bytes)
{
    const char* unit[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    int u = 0;
    while (bytes >= 1024.0 && u < 4) {
        bytes /= 1024.0;
        ++u;
    }
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f %s", bytes < 10 && u > 0 ? 2 : 1, bytes, unit[u]);
    return buf;
}

const std::vector<std::string>& datasetNames()
{
    static const std::vector<std::string> n = {"Synthetic CT 4096^3 (128 GiB, generated on demand)",
                                               "Synthetic CT 1024^3 (2 GiB, generated on demand)", "NRRD file"};
    return n;
}

/// Application-side glue: the brick source library, the StreamingControl the renderer reports into, the
/// streamed volume entity and the knobs of the panel.
class Streaming {
public:
    explicit Streaming(NativeApp& app)
        : m_app(app), m_library(std::make_shared<BrickedVolumeLibrary>()), m_control(std::make_shared<StreamingControl>())
    {
    }
    ~Streaming()
    {
        if (m_thread.joinable())
            m_thread.join();
    }

    /// Registers the extractor and renderer (call from the init setup callback).
    void setup(EngineBuilder& b)
    {
        b.addExtractor<StreamedVolumeComponent, StreamedVolumeItem>(streamedVolumeExtractor())
            .addRenderer(std::make_unique<StreamingVolumeRenderer>(m_library, m_control));
    }

    // state
    int dataset = 0;
    std::string nrrdPath, error, info;
    bool loading = false;
    double cacheMb = 64.0, lodBias = 1.0;
    int uploads = 8, mode = 0 /*0 DVR, 1 MIP*/, preset = 0;
    bool shaded = true;
    StreamingStats stats;

    static std::vector<std::string> presetNames()
    {
        std::vector<std::string> n;
        for (const Look& l : looks())
            n.emplace_back(l.name);
        return n;
    }

    void startDataset()
    {
        if (m_thread.joinable())
            m_thread.join();
        error.clear();
        loading = true;
        if (dataset == 2) {
            if (nrrdPath.empty()) {
                loading = false;
                error = "Start the program with the path of an NRRD file to stream it.";
                return;
            }
            m_ready = false;
            m_pendingSource.reset();
            m_pendingError.clear();
            m_thread = std::thread([this, path = nrrdPath] {
                auto volume = loadNrrd(path);
                if (!volume) {
                    m_pendingError = volume.error().message;
                } else if (auto source = ImageVolumeBrickSource::create(volume.value(), 64)) {
                    m_pendingSource = source.value();
                } else {
                    m_pendingError = source.error().message;
                }
                m_ready = true;
            });
            return;
        }
        // The generated phantoms are ready at once: nothing is computed until a brick is asked for.
        auto source = dataset == 0 ? makePhantom(4096, 0.1) : makePhantom(1024, 0.4);
        sourceReady(source, source ? std::string() : std::string("could not create the phantom"));
    }

    /// Per frame: picks up a finished NRRD load, applies debounced settings and refreshes the stats.
    void frame(double dt)
    {
        if (m_ready.exchange(false)) {
            m_thread.join();
            sourceReady(m_pendingSource, m_pendingError);
        }
        if (m_settingsDirty) {
            m_settingsTimer += dt;
            if (m_settingsTimer > 0.25) { // the cache rebuilds on a change: wait until a drag has settled
                applySettings();
                m_settingsDirty = false;
            }
        }
        stats = m_control->stats();
    }

    void settingsEdited()
    {
        m_settingsDirty = true;
        m_settingsTimer = 0;
    }
    void applySettings()
    {
        StreamingSettings s = m_control->settings();
        s.cacheBytes = static_cast<std::int64_t>(std::clamp(cacheMb, 8.0, 4096.0) * 1024.0 * 1024.0);
        s.lodBias = std::clamp(lodBias, 0.25, 16.0);
        s.uploadsPerFrame = std::clamp(uploads, 1, 64);
        s.loaderThreads = std::max(static_cast<int>(std::thread::hardware_concurrency()) - 2, 2);
        m_control->setSettings(s);
    }

    void applyLook()
    {
        if (!m_source || !m_populated)
            return;
        const BrickedVolumeInfo& vi = m_source->info();
        const bool ct = vi.minValue < -500 && vi.maxValue > 500;
        const Look& look = looks()[static_cast<std::size_t>(std::clamp(preset, 0, int(looks().size()) - 1))];
        const bool mip = mode == 1;
        m_app.scene().patchComponent<StreamedVolumeComponent>(m_entity, [&](StreamedVolumeComponent& vc) {
            vc.volume = m_handle;
            if (!ct) { // not Hounsfield units: show the data's own range with a plain ramp
                vc.mode = mip ? VolumeRenderMode::Mip : VolumeRenderMode::Dvr;
                vc.window = WindowLevel::fromRange(vi.minValue, vi.maxValue);
                vc.transferFunction = mip ? TransferFunction::opaqueGrayscale() : TransferFunction::grayscale();
                vc.shaded = false;
            } else if (mip) {
                vc.mode = VolumeRenderMode::Mip;
                vc.window = WindowLevel::bone();
                vc.transferFunction = TransferFunction::opaqueGrayscale();
                vc.shaded = false;
            } else {
                vc.mode = VolumeRenderMode::Dvr;
                vc.window = look.window;
                vc.transferFunction = transferFor(look);
                vc.shaded = shaded;
                // The presets give opacity per voxel for ~1 mm voxels; keep the absorption per millimetre.
                const Vec3 sp = vi.geometry.spacing;
                vc.opacityScale = static_cast<float>(std::min({sp.x, sp.y, sp.z, 1.0}));
            }
        });
    }

    void resetCamera()
    {
        if (!m_source)
            return;
        const VolumeGeometry& g = m_source->info().geometry;
        const Vec3 c = g.centerPatient();
        const double diagonal = length(g.extentMm());
        CameraComponent cam = m_app.cameraComponent();
        cam.nearPlane = std::max(diagonal * 0.001, 0.5);
        cam.farPlane = diagonal * 6.0;
        m_app.setCameraComponent(cam);
        m_app.orbit().setAzimuth(-90.0); // from the front of the patient (anterior is -Y in LPS)
        m_app.orbit().setElevation(8.0);
        m_app.frame(c, diagonal * 0.38);
    }

    void cycleDataset()
    {
        dataset = (dataset + 1) % 3;
        startDataset();
    }

private:
    void sourceReady(std::shared_ptr<IBrickSource> source, const std::string& err)
    {
        loading = false;
        error = err;
        if (!source)
            return;
        m_source = std::move(source);
        if (m_handle.isValid())
            (void)m_library->update(m_handle, m_source);
        else if (auto h = m_library->add(m_source))
            m_handle = h.value();

        const BrickedVolumeInfo& vi = m_source->info();
        const auto& g = vi.geometry;
        char buf[256];
        std::snprintf(buf, sizeof buf, "%d x %d x %d voxels of %.3g mm, %s at full resolution", g.dims[0], g.dims[1], g.dims[2],
                      g.spacing.x, sizeText(static_cast<double>(vi.fullBytes())).c_str());
        info = buf;
        if (!m_populated) {
            Scene& scene = m_app.scene();
            m_entity = scene.createEntity("Streamed volume");
            StreamedVolumeComponent vc;
            vc.volume = m_handle;
            scene.addComponent<StreamedVolumeComponent>(m_entity, vc);
            m_populated = true;
        }
        applySettings();
        applyLook();
        resetCamera();
    }

    NativeApp& m_app;
    std::shared_ptr<BrickedVolumeLibrary> m_library;
    std::shared_ptr<StreamingControl> m_control;
    std::shared_ptr<IBrickSource> m_source;
    BrickedVolumeHandle m_handle;
    Entity m_entity;
    bool m_populated = false;

    std::thread m_thread;
    std::atomic<bool> m_ready{false};
    std::shared_ptr<IBrickSource> m_pendingSource;
    std::string m_pendingError;

    bool m_settingsDirty = false;
    double m_settingsTimer = 0;
};

} // namespace

int main(int argc, char** argv)
{
    // --dataset and --cache are ours; hand the rest to the framework.
    int dataset = -1;
    double cacheMb = -1;
    std::vector<char*> rest{argv[0]};
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--dataset" && i + 1 < argc)
            dataset = std::atoi(argv[++i]);
        else if (a == "--cache" && i + 1 < argc)
            cacheMb = std::atof(argv[++i]);
        else
            rest.push_back(argv[i]);
    }

    NativeApp app({.title = "MVX volume streaming"});
    if (const int rc = app.parseArgs(static_cast<int>(rest.size()), rest.data(),
                                     "  [volume.nrrd]  NRRD file to stream (default: synthetic 4096^3 CT phantom)\n"
                                     "  --dataset 0|1|2  0 phantom 4096^3, 1 phantom 1024^3, 2 NRRD file\n"
                                     "  --cache MB       GPU brick cache size");
        rc >= 0)
        return rc;

    Streaming st(app);
    if (!app.init(EngineConfig{}, [&](EngineBuilder& b) { st.setup(b); }))
        return 1;

    if (cacheMb > 0)
        st.cacheMb = std::clamp(cacheMb, 8.0, 4096.0);
    if (!app.positional().empty()) {
        st.nrrdPath = app.positional()[0];
        st.dataset = 2;
    } else if (dataset >= 0) {
        st.dataset = std::clamp(dataset, 0, 2);
    }
    st.startDataset();

    const std::vector<std::string> modes{"DVR", "MIP"};
    const auto presets = Streaming::presetNames();
    app.setHelp("drag: orbit  right-drag: pan  wheel: zoom  Tab: dataset  M: DVR/MIP  P: preset  S: shaded  +/-: cache  [ ]: LOD  U: uploads  R: reset  Esc: quit");

    bool lastSettled = true;
    Callbacks cb;
    cb.onFrame = [&](double dt) {
        st.frame(dt);
        // headless runs: report once when the view has settled
        const bool settled = st.stats.active && st.stats.streamer.settled;
        if (settled && !lastSettled) {
            const auto& s = st.stats.streamer;
            std::fprintf(stderr, "streaming: %d/%d bricks in view, %d pending [settled]\n", s.leavesResident, s.leaves,
                         s.pendingLoads);
        }
        lastSettled = settled;
    };
    cb.onUi = [&](Ui& ui) {
        const StreamingStats& ss = st.stats;
        const StreamerStats& s = ss.streamer;
        const bool active = ss.active;
        if (active && !s.settled)
            ui.textColored(1.0f, 0.83f, 0.47f, "streaming ... " + std::to_string(s.pendingLoads) + " bricks pending");
        ui.text("Dataset");
        if (ui.combo("##dataset", st.dataset, datasetNames()))
            st.startDataset();
        ui.textWrapped(st.loading ? "loading ..." : (!st.error.empty() ? st.error : st.info));

        char buf[128];
        std::snprintf(buf, sizeof buf, "GPU cache: %d MiB", int(std::lround(st.cacheMb)));
        ui.separator();
        ui.text(buf);
        float cache = static_cast<float>(st.cacheMb);
        if (ui.slider("##cache", cache, 8.0f, 1024.0f, "%.0f MiB")) {
            st.cacheMb = std::round(cache / 8.0f) * 8.0f; // steps of 8, applied once the drag settles
            st.settingsEdited();
        }
        ui.textWrapped("The most video memory the volume may use. It can be a tiny fraction of the volume: the view is coarsened to fit.");

        ui.separator();
        std::snprintf(buf, sizeof buf, "Level of detail bias: %.2f", st.lodBias);
        ui.text(buf);
        float lod = static_cast<float>(st.lodBias);
        if (ui.slider("##lod", lod, 0.5f, 8.0f, "%.2f")) {
            st.lodBias = lod;
            st.settingsEdited();
        }
        ui.textWrapped("1 = about one voxel per pixel. Larger is coarser and needs fewer bricks.");

        ui.separator();
        ui.text("Brick uploads per frame");
        if (ui.sliderInt("##uploads", st.uploads, 1, 32))
            st.settingsEdited();

        ui.separator();
        ui.text("Look");
        bool look = ui.combo("##mode", st.mode, modes);
        ui.beginDisabled(st.mode != 0);
        look |= ui.combo("##preset", st.preset, presets);
        look |= ui.checkbox("Shaded", st.shaded);
        ui.endDisabled();
        if (look)
            st.applyLook();
        if (ui.button("Reset camera"))
            st.resetCamera();

        ui.separator();
        ui.text("Streaming");
        if (active) {
            auto row = [&](const char* name, const std::string& value) { ui.textWrapped(std::string(name) + ": " + value); };
            const double share = ss.fullBytes > 0 ? 100.0 * double(ss.cacheBytes) / double(ss.fullBytes) : 0.0;
            std::snprintf(buf, sizeof buf, " (%.2g %%)", share);
            row("Volume", sizeText(double(ss.fullBytes)) + " full resolution");
            row("GPU cache", sizeText(double(ss.cacheBytes)) + buf);
            row("Pyramid", std::to_string(ss.levels) + " levels, " + std::to_string(ss.brickSize) + "^3 bricks");
            row("Slots used", std::to_string(s.slotsUsed) + " / " + std::to_string(s.slotCount));
            row("Bricks in view", std::to_string(s.leavesResident) + " / " + std::to_string(s.leaves) + "  (" +
                                      std::to_string(s.emptyLeaves) + " invisible skipped)");
            std::string levels;
            for (std::size_t l = 0; l < s.residentPerLevel.size(); ++l)
                if (s.residentPerLevel[l] > 0)
                    levels += (levels.empty() ? "L" : "   L") + std::to_string(l) + ": " + std::to_string(s.residentPerLevel[l]);
            ui.text("Resident per level:");
            ui.textWrapped(levels);
            const bool coarse = s.effectiveLodBias > st.lodBias * 1.001;
            std::snprintf(buf, sizeof buf, "Effective LOD bias: %.2f%s", s.effectiveLodBias, coarse ? "  (coarsened to fit)" : "");
            if (coarse)
                ui.textColored(1.0f, 0.83f, 0.47f, buf);
            else
                ui.text(buf);
            row("Pending loads", std::to_string(s.pendingLoads));
            row("Bricks read", std::to_string(s.bricksLoaded) + "  (" + sizeText(double(s.bytesUploaded)) + " uploaded)");
            row("Evictions", std::to_string(s.evictions));
            // text progress bar: bricks of the view that are resident at the wanted resolution
            const int total = std::max(s.leaves, 1);
            const int cells = 30, filled = std::clamp(s.leavesResident * cells / total, 0, cells);
            ui.text("[" + std::string(std::size_t(filled), '#') + std::string(std::size_t(cells - filled), '-') + "]");
        }
    };
    cb.onKey = [&](int key) {
        bool look = false;
        switch (key) {
        case GLFW_KEY_TAB: st.cycleDataset(); break;
        case GLFW_KEY_M: st.mode = (st.mode + 1) % 2; look = true; break;
        case GLFW_KEY_P: st.preset = (st.preset + 1) % int(presets.size()); look = true; break;
        case GLFW_KEY_S: st.shaded = !st.shaded; look = true; break;
        case GLFW_KEY_EQUAL: case GLFW_KEY_KP_ADD: st.cacheMb = std::min(st.cacheMb * 2.0, 1024.0); st.settingsEdited(); break;
        case GLFW_KEY_MINUS: case GLFW_KEY_KP_SUBTRACT: st.cacheMb = std::max(st.cacheMb * 0.5, 8.0); st.settingsEdited(); break;
        case GLFW_KEY_LEFT_BRACKET: st.lodBias = std::max(st.lodBias / 1.25, 0.5); st.settingsEdited(); break;
        case GLFW_KEY_RIGHT_BRACKET: st.lodBias = std::min(st.lodBias * 1.25, 8.0); st.settingsEdited(); break;
        case GLFW_KEY_U: st.uploads = st.uploads >= 32 ? 1 : st.uploads * 2; st.settingsEdited(); break;
        case GLFW_KEY_R: st.resetCamera(); break;
        default: break;
        }
        if (look)
            st.applyLook();
    };
    return app.run(std::move(cb));
}
