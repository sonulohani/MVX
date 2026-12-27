// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Representative load benchmarks: the example bone meshes and the example NRRD volume, from file to
// steady-state frames, with the profiler zones of the engine printed at the end.
//
//   mvx_bench [mesh|volume|upload|pick|segmentation|all] [--frames N] [--reps N] [--validation] [--json] [--pipeline-cache FILE]
//
// Per scenario it reports: CPU load (disk -> memory), the first frame (GPU upload + pipeline
// creation), and the steady-state frame time (mean / p95 / max). Run a Release build.
//
// `pick` measures GPU picking (docs/picking_system.md, "Performance") on generated scenes: the round trip of a
// synchronous pick, and for continuous asynchronous hovering the CPU time of PickingSystem::update(), the GPU
// time of a pick and its latency. `segmentation` (also part of `pick`) does the same over 512^3 label maps.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include <mvx/core/Profiler.hpp>
#include <mvx/csg/CsgComponent.hpp>
#include <mvx/csg/CsgRenderer.hpp>
#include <mvx/imaging/Phantom.hpp>
#include <mvx/picking/PickingSystem.hpp>
#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/geometry/MeshIo.hpp>
#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/imaging/NrrdIo.hpp>
#include <mvx/imaging/VolumeLibrary.hpp>
#include <mvx/rendering/MeshRenderer.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/volume/VolumeItem.hpp>
#include <mvx/volume/VolumeRenderer.hpp>
#ifdef MVX_BENCH_SEGMENTATION
#include <mvx/segmentation/SegmentationRenderer.hpp>
#endif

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

// ---- picking -------------------------------------------------------------------------------------------------

struct PickScene {
    std::shared_ptr<MeshLibrary> meshes = std::make_shared<MeshLibrary>();
    std::shared_ptr<VolumeLibrary> volumes = std::make_shared<VolumeLibrary>();
#ifdef MVX_BENCH_SEGMENTATION
    std::shared_ptr<LabelVolumeLibrary> labels = std::make_shared<LabelVolumeLibrary>();
#endif
    std::unique_ptr<Engine> engine;
    PickTargets targets = PickTargets::All;
    SegmentationPickOptions segmentation;
    std::uint32_t maxHits = 1;
    bool layerPerView = false; ///< view v sees layer v only
    Scene scene;
    std::vector<Entity> cameras; ///< one per view

    bool build(const Options& o)
    {
        EngineBuilder b;
        b.setConfig(makeConfig(o));
        b.setMeshProvider(meshes);
        b.addRenderer<MeshRenderer>();
        b.addSceneExtractor(csgSceneExtractor(meshes));
        b.addRenderer<CsgRenderer>();
        b.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor());
        b.addRenderer(std::make_unique<VolumeRenderer>(volumes));
#ifdef MVX_BENCH_SEGMENTATION
        b.addExtractor<SegmentationComponent, SegmentationItem>(segmentationExtractor());
        b.addRenderer(std::make_unique<SegmentationRenderer>(labels, volumes));
#endif
        b.setRenderGraph(makeCsgRenderGraph());
        auto e = b.build();
        if (!e) {
            std::fprintf(stderr, "engine: %s\n", e.error().message.c_str());
            return false;
        }
        engine = std::move(e).value();
        addCamera(0);
        return true;
    }
    void addCamera(std::uint32_t layer)
    {
        const Entity camera = scene.createEntity("Camera");
        CameraComponent c;
        c.projection = CameraComponent::Projection::Orthographic;
        c.orthoHeight = 200;
        c.farPlane = 5000;
        scene.addComponent<CameraComponent>(camera, c);
        scene.setLocalTransform(camera, Transform::fromTranslation({0, 0, 800}));
        cameras.resize(std::max<std::size_t>(cameras.size(), layer + 1));
        cameras[layer] = camera;
    }
    Entity mesh(TriangleMesh m, const Vec3& at)
    {
        const Entity e = scene.createEntity("Mesh");
        scene.addComponent<MeshComponent>(e, MeshComponent{meshes->add(std::move(m)).value()});
        scene.addComponent<MaterialComponent>(e, MaterialComponent{});
        scene.setLocalTransform(e, Transform::fromTranslation(at));
        return e;
    }
};

void benchPickScene(const Options& o, const char* name, PickScene& s)
{
    const Size size(1024, 1024);
    // upload everything once
    auto target = OffscreenTarget::create(s.engine->graphics(), size);
    if (!target ||
        !s.engine->render(s.scene, s.cameras.front(), RenderTargetInfo::fromOffscreen(*target.value())))
        std::exit(2);
    const auto snapshot = s.engine->extract(s.scene);
    auto options = [&](int i) {
        PickOptions p = pickEverything();
        p.viewport = size;
        p.query.targets = s.targets;
        p.query.segmentation = s.segmentation;
        p.query.maxHits = s.maxHits;
        p.pixel = Point(412 + (i * 37) % 200, 412 + (i * 61) % 200); // moves like a mouse, over the content
        return p;
    };

    Series sync;
    int hits = 0;
    (void)s.engine->pickHits(snapshot, s.cameras.front(), options(0)); // warm-up: creates the pick pipelines
    for (int i = 0; i < o.frames; ++i) {
        const auto t = Clock::now();
        auto r = s.engine->pickHits(snapshot, s.cameras[std::size_t(i) % s.cameras.size()], options(i));
        if (!r)
            std::exit(2);
        sync.add(msSince(t));
        hits += r.value().empty() ? 0 : 1;
    }

    // continuous hovering: one coalesced request per view and iteration, never waiting for the GPU
    PickingSystem picking(*s.engine);
    Series cpu, gpu, latency;
    for (int i = 0; i < o.frames; ++i) {
        const auto t = Clock::now();
        for (std::size_t v = 0; v < s.cameras.size(); ++v) {
            PickRequest r;
            r.snapshot = snapshot;
            r.camera = s.cameras[v];
            r.options = options(i);
            if (s.layerPerView)
                r.options.layerMask = 1u << v;
            r.view = v;
            r.coalesceKey = v + 1;
            if (!picking.request(std::move(r), [&](const PickResult& result) {
                    if (result.status != PickStatus::Completed)
                        return;
                    latency.add(result.latencyMilliseconds);
                    if (result.gpuMilliseconds >= 0)
                        gpu.add(result.gpuMilliseconds);
                }))
                std::exit(2);
        }
        picking.update();
        cpu.add(msSince(t));
        std::this_thread::sleep_for(std::chrono::microseconds(500));
    }
    (void)picking.flush();
    const PickingStats stats = picking.stats();
    if (o.json)
        std::printf("{\"scenario\":\"pick\",\"name\":\"%s\",\"syncMeanMs\":%.3f,\"syncP95Ms\":%.3f,"
                    "\"updateCpuMeanMs\":%.4f,\"gpuMeanMs\":%.4f,\"latencyMeanMs\":%.3f,\"latencyP95Ms\":%.3f,"
                    "\"memoryBytes\":%llu}\n",
                    name, sync.mean(), sync.percentile(0.95), cpu.mean(), gpu.mean(), latency.mean(),
                    latency.percentile(0.95), static_cast<unsigned long long>(stats.memoryBytes));
    else
        std::printf("%-22s hit %3d%% | sync %7.3f p95 %7.3f ms | hover: cpu %6.3f ms, gpu %7.3f ms, latency %7.3f "
                    "p95 %7.3f ms, %llu done | %.0f KiB\n",
                    name, 100 * hits / std::max(o.frames, 1), sync.mean(), sync.percentile(0.95), cpu.mean(), gpu.mean(),
                    latency.mean(), latency.percentile(0.95), static_cast<unsigned long long>(stats.completed),
                    static_cast<double>(stats.memoryBytes) / 1024.0);
}

void benchPick(const Options& o)
{
    auto run = [&](const char* name, const std::function<void(PickScene&)>& fill) {
        PickScene s;
        if (!s.build(o))
            std::exit(1);
        fill(s);
        benchPickScene(o, name, s);
    };
    // one mesh, growing: the resolve cost must not grow with the triangle count
    for (const auto& [name, segments] : {std::pair<const char*, int>{"mesh 20k triangles", 100},
                                         {"mesh 200k triangles", 320},
                                         {"mesh 2M triangles", 1000}})
        run(name, [segments](PickScene& s) { s.mesh(primitives::makeSphere(90, segments * 2, segments / 2), {}); });
    run("500 meshes", [](PickScene& s) {
        const auto sphere = primitives::makeSphere(5, 48, 24);
        const MeshHandle shared = s.meshes->add(sphere).value();
        for (int i = 0; i < 500; ++i) {
            const Entity e = s.scene.createEntity("Mesh");
            s.scene.addComponent<MeshComponent>(e, MeshComponent{shared});
            s.scene.addComponent<MaterialComponent>(e, MaterialComponent{});
            s.scene.setLocalTransform(e, Transform::fromTranslation(
                                             {(i % 10) * 12.0 - 54, ((i / 10) % 10) * 12.0 - 54, (i / 100) * 12.0}));
        }
    });
    auto addCt = [](PickScene& s, VolumeHandle h, VolumeRenderMode mode, const SlicePlane& slice, std::uint32_t mask) {
        const Entity e = s.scene.createEntity("Volume");
        VolumeComponent v;
        v.volume = h;
        v.mode = mode;
        v.slice = slice;
        s.scene.addComponent<VolumeComponent>(e, v);
        s.scene.addComponent<RenderLayerComponent>(e, RenderLayerComponent{mask});
    };
    const auto ct = makeCtPhantom(384, 0.4);
    if (!ct)
        std::exit(1);
    for (const auto& [name, mode] : {std::pair<const char*, VolumeRenderMode>{"CT 384^3 DVR", VolumeRenderMode::Dvr},
                                     {"CT 384^3 MIP", VolumeRenderMode::Mip}})
        run(name, [&, mode = mode](PickScene& s) { addCt(s, s.volumes->add(ct.value()).value(), mode, {}, 1u); });
    run("CT 384^3 3 MPR views", [&](PickScene& s) {
        const VolumeHandle h = s.volumes->add(ct.value()).value();
        for (int axis = 0; axis < 3; ++axis)
            addCt(s, h, VolumeRenderMode::Slice, SlicePlane::alongVoxelAxis(ct.value()->geometry(), axis, 0.5), 1u);
        s.addCamera(1);
        s.addCamera(2);
    });
    run("CSG 4 bases, 16 tools", [](PickScene& s) {
        for (int b = 0; b < 4; ++b) {
            const Vec3 at{b % 2 ? 30.0 : -30.0, b / 2 ? 30.0 : -30.0, 0};
            const Entity base = s.mesh(primitives::makeSphere(40, 96, 48), at);
            CsgComponent c;
            c.role = CsgRole::Base;
            c.instanceId = static_cast<std::uint32_t>(b + 1);
            s.scene.addComponent<CsgComponent>(base, c);
            for (int t = 0; t < 4; ++t) {
                const Entity tool = s.mesh(primitives::makeSphere(12, 48, 24),
                                           at + Vec3{t % 2 ? 18.0 : -18.0, t / 2 ? 18.0 : -18.0, 34});
                CsgComponent tc;
                tc.role = t == 3 ? CsgRole::Paint : CsgRole::Subtract;
                tc.targetId = static_cast<std::uint32_t>(b + 1);
                s.scene.addComponent<CsgComponent>(tool, tc);
            }
        }
    });
}

#ifdef MVX_BENCH_SEGMENTATION
/// An n^3 map over a 200 mm cube: `side`^3 balls, each with its own label, `fill` of a cell wide.
std::shared_ptr<const LabelVolume> ballLabels(int n, int side, double fill)
{
    VolumeGeometry g;
    g.dims = {n, n, n};
    const double mm = 200.0 / n;
    g.spacing = {mm, mm, mm};
    g.origin = {-100 + mm / 2, -100 + mm / 2, -100 + mm / 2};
    std::vector<std::uint16_t> voxels(static_cast<std::size_t>(n) * n * n, 0);
    const double cell = static_cast<double>(n) / side, r2 = (cell * fill / 2) * (cell * fill / 2);
    std::size_t at = 0;
    for (int k = 0; k < n; ++k)
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i, ++at) {
                const int c[3]{static_cast<int>(i / cell), static_cast<int>(j / cell), static_cast<int>(k / cell)};
                const double d[3]{i + 0.5 - (c[0] + 0.5) * cell, j + 0.5 - (c[1] + 0.5) * cell,
                                  k + 0.5 - (c[2] + 0.5) * cell};
                if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= r2)
                    voxels[at] = static_cast<std::uint16_t>(1 + c[0] + side * (c[1] + side * c[2]));
            }
    return LabelVolume::create(g, voxels).value();
}

void benchPickSegmentation(const Options& o)
{
    const auto few = ballLabels(512, 3, 0.8); // 27 structures, one in the middle
    const auto many = ballLabels(512, 16, 0.8);
    auto add = [](PickScene& s, LabelVolumeHandle h, SegmentationViewMode mode, int axis, std::uint32_t mask) {
        const Entity e = s.scene.createEntity("Segmentation");
        SegmentationComponent c;
        c.labels = h;
        c.mode = mode;
        c.slice.normal = axis == 0 ? Vec3{1, 0, 0} : axis == 1 ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
        c.slice.point = {6.25, 6.25, 6.25}; // through the middle of a row of balls
        s.scene.addComponent<SegmentationComponent>(e, c);
        s.scene.addComponent<RenderLayerComponent>(e, RenderLayerComponent{mask});
        // turned, so that rays cross the voxel grid obliquely
        Transform t;
        t.rotation = quatFromAxisAngle(normalized(Vec3{1, 1, 0}), radians(20));
        if (mode == SegmentationViewMode::Slice) // turn the plane towards the camera
            t.rotation = axis == 0   ? quatFromAxisAngle({0, 1, 0}, radians(-90))
                         : axis == 1 ? quatFromAxisAngle({1, 0, 0}, radians(90))
                                     : Quat{};
        s.scene.setLocalTransform(e, t);
    };
    auto run = [&](const char* name, const std::function<void(PickScene&)>& fill) {
        PickScene s;
        if (!s.build(o))
            std::exit(1);
        s.targets = PickTargets::Segmentation;
        fill(s);
        const auto start = Clock::now();
        auto first = s.engine->pickHits(s.engine->extract(s.scene), s.cameras.front(), [&] {
            PickOptions p = pickEverything();
            p.viewport = Size(1024, 1024);
            p.pixel = Point(512, 512);
            return p;
        }());
        if (!first) {
            std::fprintf(stderr, "%s: %s\n", name, first.error().message.c_str());
            std::exit(2);
        }
        if (!o.json)
            std::printf("%-22s first pick (upload and pipelines) %.0f ms, %.0f MiB on the GPU\n", name, msSince(start),
                        static_cast<double>(s.engine->graphics().trackedGpuBytes()) / (1 << 20));
        benchPickScene(o, name, s);
    };
    auto one = [&](PickScene& s, const std::shared_ptr<const LabelVolume>& v, SegmentationViewMode mode) {
        add(s, s.labels->add(v).value(), mode, 2, 1u);
    };
    run("labels 512^3 3D", [&](PickScene& s) { one(s, few, SegmentationViewMode::Volume); });
    run("4096 labels 3D", [&](PickScene& s) { one(s, many, SegmentationViewMode::Volume); });
    run("4096 labels, regions", [&](PickScene& s) {
        one(s, many, SegmentationViewMode::Volume);
        s.segmentation.policy = SegmentationPickPolicy::AllRegions;
        s.maxHits = 16;
    });
    run("labels miss (empty)", [&](PickScene& s) {
        one(s, many, SegmentationViewMode::Volume);
        s.segmentation.policy = SegmentationPickPolicy::SpecificLabel; // never found: the whole ray is walked
        s.segmentation.labelId = 60000;
    });
    run("4 segmentations 3D", [&](PickScene& s) {
        const LabelVolumeHandle h = s.labels->add(many).value();
        for (int i = 0; i < 4; ++i)
            add(s, h, SegmentationViewMode::Volume, 2, 1u);
        s.maxHits = 8;
    });
    run("labels 3 MPR views", [&](PickScene& s) {
        const LabelVolumeHandle h = s.labels->add(many).value();
        for (int axis = 0; axis < 3; ++axis) {
            add(s, h, SegmentationViewMode::Slice, axis, 1u << axis);
        }
        s.layerPerView = true;
        s.addCamera(1);
        s.addCamera(2);
    });
    run("mesh + labels", [&](PickScene& s) {
        one(s, few, SegmentationViewMode::Volume);
        s.mesh(primitives::makeSphere(60, 640, 160), {});
        s.targets = PickTargets::Geometry | PickTargets::Segmentation;
        s.maxHits = 4;
    });
}
#endif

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
        else if (a == "mesh" || a == "volume" || a == "upload" || a == "pick" || a == "segmentation" || a == "all")
            o.scenario = a;
        else {
            std::fprintf(stderr, "usage: mvx_bench [mesh|volume|upload|pick|segmentation|all] [--frames N] [--reps N] [--validation] [--json] [--pipeline-cache FILE]\n");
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
        if (o.scenario == "all" || o.scenario == "pick")
            benchPick(o);
#ifdef MVX_BENCH_SEGMENTATION
        if (o.scenario == "all" || o.scenario == "pick" || o.scenario == "segmentation")
            benchPickSegmentation(o);
#endif
    }
    if (!o.json)
        std::printf("\nprofiler zones (all repetitions)\n%s", Profiler::report().c_str());
    return 0;
}
