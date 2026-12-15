// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Representative load benchmarks: the example bone meshes and the example NRRD volume, from file to
// steady-state frames, with the profiler zones of the engine printed at the end.
//
//   mvx_bench [mesh|volume|all] [--frames N] [--reps N] [--validation] [--json] [--pipeline-cache FILE]
//
// Per scenario it reports: CPU load (disk -> memory), the first frame (GPU upload + pipeline
// creation), and the steady-state frame time (mean / p95 / max). Run a Release build.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include <mvx/core/Profiler.hpp>
#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/geometry/MeshIo.hpp>
#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/imaging/NrrdIo.hpp>
#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/rendering/MeshRenderer.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/volume/VolumeItem.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

using namespace mvx;
using Clock = std::chrono::steady_clock;

namespace {

double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

struct Options {
    std::string scenario = "all";
    int frames = 120;
    int reps = 3;
    bool validation = false;
    bool json = false;
    bool asyncMeshes = false;
    std::string pipelineCache;   // --pipeline-cache FILE: persist compiled pipelines between runs
};

struct Series {
    std::vector<double> v;
    void add(double x) { v.push_back(x); }
    [[nodiscard]] double mean() const
    {
        double s = 0;
        for (double x : v)
            s += x;
        return v.empty() ? 0 : s / static_cast<double>(v.size());
    }
    [[nodiscard]] double percentile(double p) const
    {
        if (v.empty())
            return 0;
        std::vector<double> s = v;
        std::sort(s.begin(), s.end());
        return s[std::min(s.size() - 1, static_cast<std::size_t>(p * static_cast<double>(s.size())))];
    }
    [[nodiscard]] double max() const { return v.empty() ? 0 : *std::max_element(v.begin(), v.end()); }
};

struct Result1 {
    std::string name;
    double loadMs = 0, firstFrameMs = 0;
    Series frames;
    double bytes = 0;
};

void print(const Options& o, const Result1& r)
{
    if (o.json) {
        std::printf("{\"scenario\":\"%s\",\"loadMs\":%.3f,\"firstFrameMs\":%.3f,\"frameMeanMs\":%.3f,\"frameP95Ms\":%.3f,"
                    "\"frameMaxMs\":%.3f,\"gpuBytes\":%.0f}\n",
                    r.name.c_str(), r.loadMs, r.firstFrameMs, r.frames.mean(), r.frames.percentile(0.95), r.frames.max(),
                    r.bytes);
        return;
    }
    std::printf("%-8s load %9.2f ms | first frame %9.2f ms | steady mean %7.3f p95 %7.3f max %7.3f ms | GPU %.1f MiB\n",
                r.name.c_str(), r.loadMs, r.firstFrameMs, r.frames.mean(), r.frames.percentile(0.95), r.frames.max(),
                r.bytes / (1024.0 * 1024.0));
}

EngineConfig makeConfig(const Options& o)
{
    EngineConfig c;
    c.graphics.validationEnabled = o.validation;
    c.resources.asyncMeshPreparation = o.asyncMeshes;
    c.graphics.pipelineCachePath = o.pipelineCache;
    return c;
}

Result1 benchMesh(const Options& o)
{
    Result1 res;
    res.name = "mesh";
    const std::filesystem::path dir = MVX_BENCH_ASSETS_DIR;
    std::vector<TriangleMesh> meshes;
    const auto t0 = Clock::now();
    for (const auto& e : std::filesystem::directory_iterator(dir)) {
        if (e.path().extension() != ".stl")
            continue;
        auto m = loadStl(e.path().string());
        if (!m) {
            std::fprintf(stderr, "load failed: %s\n", m.error().message.c_str());
            std::exit(1);
        }
        meshes.push_back(withNormals(weldVertices(std::move(m).value()), NormalMode::FaceVertex, 60.0));
    }
    res.loadMs = msSince(t0);

    EngineBuilder builder;
    builder.setConfig(makeConfig(o));
    builder.addRenderer<MeshRenderer>();
    auto e = builder.build();
    if (!e) {
        std::fprintf(stderr, "engine: %s\n", e.error().message.c_str());
        std::exit(1);
    }
    auto engine = std::move(e).value();
    auto target = OffscreenTarget::create(engine->graphics(), Size(1280, 720), rhi::Texture::RGBA8, 4);
    if (!target) {
        std::fprintf(stderr, "target: %s\n", target.error().message.c_str());
        std::exit(1);
    }
    Scene scene;
    const Entity camera = scene.createEntity("Camera");
    CameraComponent cam;
    cam.farPlane = 5000;
    scene.addComponent<CameraComponent>(camera, cam);
    scene.setLocalTransform(camera, Transform::fromTranslation({0, 0, 1500}));
    for (auto& m : meshes) {
        auto h = engine->meshLibrary()->add(std::move(m));
        const Entity ent = scene.createEntity("Bone");
        scene.addComponent<MeshComponent>(ent, MeshComponent{h.value()});
        scene.addComponent<MaterialComponent>(ent, MaterialComponent{});
    }
    const auto info = RenderTargetInfo::fromOffscreen(*target.value());
    const auto t1 = Clock::now();
    double firstFrame = 0, untilComplete = 0;
    for (int n = 0;; ++n) {   // with --async-meshes the scene completes over several frames
        const auto tf = Clock::now();
        auto r = engine->render(scene, camera, info);
        if (!r)
            std::exit(2);
        if (n == 0)
            firstFrame = msSince(tf);
        if (!r.value().redrawRequested || n > 10000)
            break;
    }
    untilComplete = msSince(t1);
    res.firstFrameMs = o.asyncMeshes ? untilComplete : firstFrame;   // async: time until every mesh is on screen
    if (o.asyncMeshes)
        std::printf("  (async: first frame returned after %.2f ms, complete after %.2f ms)\n", firstFrame, untilComplete);
    for (int i = 0; i < o.frames; ++i) {
        const auto t = Clock::now();
        if (auto r = engine->render(scene, camera, info); !r)
            std::exit(2);
        res.frames.add(msSince(t));
    }
    res.bytes = static_cast<double>(engine->graphics().trackedGpuBytes());
    return res;
}

Result1 benchVolume(const Options& o)
{
    Result1 res;
    res.name = "volume";
    const std::string path = (std::filesystem::path(MVX_BENCH_ASSETS_DIR) / "sample_volume.nrrd").string();
    const auto t0 = Clock::now();
    auto vol = loadNrrd(path);
    if (!vol) {
        std::fprintf(stderr, "load failed: %s\n", vol.error().message.c_str());
        std::exit(1);
    }
    res.loadMs = msSince(t0);

    auto library = std::make_shared<VolumeLibrary>();
    EngineBuilder builder;
    builder.setConfig(makeConfig(o));
    builder.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor());
    builder.addRenderer(std::make_unique<VolumeRenderer>(library));
    auto e = builder.build();
    if (!e) {
        std::fprintf(stderr, "engine: %s\n", e.error().message.c_str());
        std::exit(1);
    }
    auto engine = std::move(e).value();
    auto target = OffscreenTarget::create(engine->graphics(), Size(1280, 720), rhi::Texture::RGBA8, 1);
    if (!target)
        std::exit(1);
    Scene scene;
    const Entity camera = scene.createEntity("Camera");
    CameraComponent cam;
    cam.farPlane = 5000;
    scene.addComponent<CameraComponent>(camera, cam);
    const Vec3 ext = vol.value()->geometry().extentMm();
    scene.setLocalTransform(camera, Transform::fromTranslation({0, 0, std::max({ext.x, ext.y, ext.z}) * 2.5}));
    const auto h = library->add(vol.value());
    const Entity ent = scene.createEntity("Volume");
    VolumeComponent vc;
    vc.volume = h.value();
    scene.addComponent<VolumeComponent>(ent, vc);

    const auto info = RenderTargetInfo::fromOffscreen(*target.value());
    const auto t1 = Clock::now();
    if (auto r = engine->render(scene, camera, info); !r)
        std::exit(2);
    res.firstFrameMs = msSince(t1);
    for (int i = 0; i < o.frames; ++i) {
        const auto t = Clock::now();
        if (auto r = engine->render(scene, camera, info); !r)
            std::exit(2);
        res.frames.add(msSince(t));
    }
    res.bytes = static_cast<double>(engine->graphics().trackedGpuBytes());
    return res;
}

/// Streaming-style traffic: a few MiB of static-buffer uploads in every frame (brick streaming does this).
Result1 benchUpload(const Options& o)
{
    Result1 res;
    res.name = "upload";
    auto ctx = GraphicsContext::createOwned(makeConfig(o).graphics, Log{});
    if (!ctx) {
        std::fprintf(stderr, "graphics: %s\n", ctx.error().message.c_str());
        std::exit(1);
    }
    GraphicsContext& gfx = *ctx.value();
    constexpr int kChunks = 8;
    constexpr std::uint32_t kChunkBytes = 512 * 1024;
    std::vector<RhiPtr<rhi::Buffer>> targets;
    for (int i = 0; i < kChunks; ++i) {
        targets.push_back(adopt(gfx.rhi()->newBuffer(rhi::Buffer::Immutable, rhi::Buffer::VertexBuffer, kChunkBytes)));
        if (!targets.back()->create())
            std::exit(1);
    }
    const std::vector<std::uint8_t> data(kChunkBytes, 0x5a);
    for (int f = 0; f < o.frames + 1; ++f) {
        const auto t = Clock::now();
        auto cb = gfx.beginOffscreenFrame();
        if (!cb)
            std::exit(2);
        rhi::ResourceUpdateBatch* up = gfx.rhi()->nextResourceUpdateBatch();
        for (auto& b : targets)
            up->uploadStaticBuffer(b.get(), data.data());
        cb.value()->resourceUpdate(up);
        if (!gfx.endOffscreenFrame())
            std::exit(2);
        (f == 0 ? res.firstFrameMs : res.loadMs) += 0;
        if (f == 0)
            res.firstFrameMs = msSince(t);
        else
            res.frames.add(msSince(t));
    }
    res.bytes = static_cast<double>(gfx.trackedGpuBytes());
    return res;
}

} // namespace

int main(int argc, char** argv)
{
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--frames" && i + 1 < argc)
            o.frames = std::atoi(argv[++i]);
        else if (a == "--reps" && i + 1 < argc)
            o.reps = std::atoi(argv[++i]);
        else if (a == "--pipeline-cache" && i + 1 < argc)
            o.pipelineCache = argv[++i];
        else if (a == "--async-meshes")
            o.asyncMeshes = true;
        else if (a == "--validation")
            o.validation = true;
        else if (a == "--json")
            o.json = true;
        else if (a == "mesh" || a == "volume" || a == "upload" || a == "all")
            o.scenario = a;
        else {
            std::fprintf(stderr, "usage: mvx_bench [mesh|volume|all] [--frames N] [--reps N] [--validation] [--json] [--pipeline-cache FILE]\n");
            return 64;
        }
    }
    Profiler::setEnabled(true);
    for (int rep = 0; rep < o.reps; ++rep) {
        if (o.scenario == "all" || o.scenario == "mesh")
            print(o, benchMesh(o));
        if (o.scenario == "all" || o.scenario == "volume")
            print(o, benchVolume(o));
        if (o.scenario == "all" || o.scenario == "upload")
            print(o, benchUpload(o));
    }
    if (!o.json)
        std::printf("\nprofiler zones (all repetitions)\n%s", Profiler::report().c_str());
    return 0;
}
