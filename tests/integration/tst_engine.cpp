// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// End-to-end tests on a real Vulkan device (skipped when none is available).
// Several of them act as a *separate consumer*: the custom component,
// extractor, renderer and pass come from examples/custom_extension and use
// only MVX's public interfaces.

#include <QtTest>

#include <tuple>

#include <GpuTestSupport.hpp>

#include <Consumer.hpp>
#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/rendering/MeshRenderer.hpp>

using namespace mvx;

namespace {

const Vec4f kBackground{0.08f, 0.09f, 0.11f, 1.0f};

struct Rig {
    std::unique_ptr<Engine> engine;
    std::unique_ptr<OffscreenTarget> target;
    Scene scene;
    Entity camera;
    MeshHandle cube;
};

TransparencyMode gTransparency = TransparencyMode::Sorted;
int gPeelLayers = 4;
bool gAsyncMeshes = false;
std::uint64_t gUploadBytesPerFrame = 0;
std::string gPipelineCachePath;   // set by the pipeline cache test only

mvx::EngineConfig testConfig()
{
    EngineConfig c;
    c.rendering.transparency = gTransparency;
    c.rendering.depthPeelLayers = gPeelLayers;
    c.graphics = test::testGraphicsConfig();
    c.graphics.pipelineCachePath = gPipelineCachePath;
    c.resources.asyncMeshPreparation = gAsyncMeshes;
    c.resources.meshUploadBytesPerFrame = gUploadBytesPerFrame;
    return c;
}

Result<std::unique_ptr<Engine>> buildEngine(EngineBuilder& b)
{
    return b.setConfig(testConfig()).setLogger(test::testLog().logger()).build();
}

/// Camera at (0,0,10) looking down -Z, a 4mm cube at the origin.
bool setupRig(Rig& rig, EngineBuilder& builder, Size size = Size(128, 128), int samples = 1)
{
    auto e = buildEngine(builder);
    if (!e) {
        qWarning() << QString::fromStdString(e.error().message);
        return false;
    }
    rig.engine = std::move(e).value();
    auto t = OffscreenTarget::create(rig.engine->graphics(), size, rhi::Texture::RGBA8, samples);
    if (!t)
        return false;
    rig.target = std::move(t).value();
    rig.camera = rig.scene.createEntity("Camera");
    rig.scene.addComponent<CameraComponent>(rig.camera, CameraComponent{});
    rig.scene.setLocalTransform(rig.camera, Transform::fromTranslation({0, 0, 10}));
    auto h = rig.engine->meshLibrary()->add(primitives::makeBox({4, 4, 4}));
    if (!h)
        return false;
    rig.cube = h.value();
    return true;
}

Entity addCube(Rig& rig, const char* name, Entity parent, Vec4f color = {1, 0, 0, 1})
{
    const Entity e = rig.scene.createEntity(name, parent);
    rig.scene.addComponent<MeshComponent>(e, MeshComponent{rig.cube});
    MaterialComponent m;
    m.baseColor = color;
    rig.scene.addComponent<MaterialComponent>(e, m);
    return e;
}

Result<FrameStats> renderToImage(Rig& rig, Image& out, const Entity* camera = nullptr)
{
    RenderOptions opts;
    opts.readback = [&](Image img) { out = std::move(img); };
    return rig.engine->render(rig.scene, camera ? *camera : rig.camera,
                              RenderTargetInfo::fromOffscreen(*rig.target), opts);
}

/// A third-party renderer that joins the unified transparency system: it only submits through
/// FramePrepareContext::submitTranslucent() and records the depth interval it is asked to draw.
class RangeProbe final : public IRenderer {
public:
    static constexpr RendererId kId = RendererId::fromName("test.range-probe");
    struct Call {
        bool opaqueDepth, nearBound, farBound, last;
        friend bool operator==(const Call&, const Call&) = default;
    };
    [[nodiscard]] RendererTraits traits() const override { return {kId, "RangeProbe", 50}; }
    void prepare(const RenderScene&, FramePrepareContext& ctx) override
    {
        mode = ctx.transparencyMode();
        depthAvailable = ctx.opaqueDepthTexture() != nullptr && ctx.opaqueDepthAvailable();
        peelRenderPass = ctx.peelTargets() != nullptr;
        oitRenderPass = ctx.translucentRenderPassDescriptor() == ctx.oitRenderPassDescriptor() && ctx.oitRenderPassDescriptor();
        ctx.submitTranslucent(sortkey::transparent(0, 0, 0.5), 0);
    }
    void render(RenderContext& ctx, const RenderQueue& queue) override
    {
        for (std::size_t i = 0; i < queue.size(); ++i) {
            const TranslucentRange& r = ctx.translucentRange();
            calls.push_back({r.opaqueDepth != nullptr, r.nearDepth != nullptr, r.farDepth != nullptr, r.last});
        }
    }
    TransparencyMode mode = TransparencyMode::Sorted;
    bool depthAvailable = false, peelRenderPass = false, oitRenderPass = false;
    std::vector<Call> calls;
};

struct SharedPair {
    std::unique_ptr<Engine> a, b;
    std::unique_ptr<OffscreenTarget> ta, tb;
    Scene sa, sb;
    Entity ca, cb;
    MeshHandle cube;
};

/// Two engines on one device (b shares a's resources and mesh library), each with its own scene and target.
bool setupSharedPair(SharedPair& p, Vec4f colorA = {1, 0, 0, 1}, Vec4f colorB = {0, 0, 1, 1})
{
    EngineBuilder ba;
    ba.addRenderer<MeshRenderer>();
    auto ea = buildEngine(ba);
    if (!ea)
        return false;
    p.a = std::move(ea).value();
    EngineBuilder bb;
    bb.shareResourcesWith(*p.a).addRenderer<MeshRenderer>();
    auto eb = buildEngine(bb);
    if (!eb)
        return false;
    p.b = std::move(eb).value();
    auto ta = OffscreenTarget::create(p.a->graphics(), Size(128, 128));
    auto tb = OffscreenTarget::create(p.b->graphics(), Size(128, 128));
    if (!ta || !tb)
        return false;
    p.ta = std::move(ta).value();
    p.tb = std::move(tb).value();
    auto h = p.a->meshLibrary()->add(primitives::makeBox({4, 4, 4}));
    if (!h || p.b->meshLibrary() != p.a->meshLibrary())
        return false;
    p.cube = h.value();
    for (auto [scene, cam, color] : {std::tuple{&p.sa, &p.ca, colorA}, std::tuple{&p.sb, &p.cb, colorB}}) {
        *cam = scene->createEntity("Camera");
        scene->addComponent<CameraComponent>(*cam, CameraComponent{});
        scene->setLocalTransform(*cam, Transform::fromTranslation({0, 0, 10}));
        const Entity e = scene->createEntity("cube");
        scene->addComponent<MeshComponent>(e, MeshComponent{p.cube});
        MaterialComponent m;
        m.baseColor = color;
        scene->addComponent<MaterialComponent>(e, m);
    }
    return true;
}

Result<FrameStats> renderPair(Engine& e, Scene& scene, Entity cam, OffscreenTarget& t, Image& out)
{
    RenderOptions o;
    o.readback = [&](Image img) { out = std::move(img); };
    return e.render(scene, cam, RenderTargetInfo::fromOffscreen(t), o);
}

bool isBackground(const test::Color& c)
{
    return std::abs(c.redF() - kBackground.x) < 0.02 && std::abs(c.greenF() - kBackground.y) < 0.02 &&
           std::abs(c.blueF() - kBackground.z) < 0.02;
}

/// Mean x of all non-background pixels (centre of mass), or -1 if none.
double centroidX(const Image& img)
{
    double sum = 0;
    int n = 0;
    for (int y = 0; y < img.height; ++y)
        for (int x = 0; x < img.width; ++x)
            if (!isBackground(test::pixelColor(img, x, y))) {
                sum += x;
                ++n;
            }
    return n ? sum / n : -1.0;
}

int coveredPixels(const Image& img)
{
    int n = 0;
    for (int y = 0; y < img.height; ++y)
        for (int x = 0; x < img.width; ++x)
            n += isBackground(test::pixelColor(img, x, y)) ? 0 : 1;
    return n;
}

} // namespace

// An application-provided renderer used by the routing test.
class CountingRenderer final : public IRenderer {
public:
    static inline int rendered = 0;
    static inline int prepared = 0;
    RendererTraits traits() const override { return {RendererId::fromName("test.counting"), "Counting", 5}; }
    void prepare(const RenderScene& scene, FramePrepareContext& ctx) override
    {
        for (const auto& m : scene.meshes())
            if (m.renderer == traits().id) {
                ++prepared;
                ctx.submit(categories::Opaque, 0, 0);
            }
    }
    void render(RenderContext&, const RenderQueue& q) override { rendered += int(q.size()); }
};

class TstEngine : public QObject {
    Q_OBJECT
private slots:
    void invalidConfigurationIsRejectedWithoutAGpu()
    {
        EngineConfig c;
        c.rendering.sampleCount = 3;
        auto r = EngineBuilder{}.setConfig(c).build();
        QVERIFY(!r.ok());
        QCOMPARE(r.error().code, ErrorCode::InvalidConfiguration);
        c = {};
        c.resources.gpuMemoryBudget = 0;
        QCOMPARE(EngineBuilder{}.setConfig(c).build().error().code, ErrorCode::InvalidConfiguration);
    }

    void verticalSliceRendersHierarchicalMesh()
    {
        MVX_CONTEXT_OR_SKIP(probe); // skip early if there is no device
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        const Entity patient = rig.scene.createEntity("Patient");
        const Entity femur = addCube(rig, "Femur", patient);
        Image img;
        auto stats = renderToImage(rig, img);
        QVERIFY2(stats.ok(), stats.ok() ? "" : stats.error().message.c_str());
        QCOMPARE(img.size(), Size(128, 128));
        QVERIFY(isBackground(test::pixelColor(img, 2, 2)));          // corner untouched
        const test::Color centre = test::pixelColor(img, 64, 64);
        QVERIFY(centre.red() > 230 && centre.green() < 90 && centre.blue() < 90); // lit red face
        QCOMPARE(stats.value().passesExecuted, 2u);
        QCOMPARE(stats.value().drawCalls, 1u);
        QCOMPARE(stats.value().meshUploads, 1u);
        QVERIFY(stats.value().sceneReextracted);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);

        // Moving the *parent* moves the child on screen (hierarchical transforms end to end).
        const double before = centroidX(img);
        rig.scene.setLocalTransform(patient, Transform::fromTranslation({2.5, 0, 0}));
        QVERIFY(renderToImage(rig, img).ok());
        QVERIFY2(centroidX(img) > before + 8, "child did not follow its parent");
        Q_UNUSED(femur);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void gpuDataIsUploadedOnceAndSceneReextractedOnlyOnChange()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        const Entity e = addCube(rig, "cube", Entity{});
        Image img;
        auto s1 = renderToImage(rig, img);
        auto s2 = renderToImage(rig, img);
        QVERIFY(s1.ok() && s2.ok());
        QCOMPARE(s1.value().meshUploads, 1u);
        QCOMPARE(s2.value().meshUploads, 0u);       // no per-frame upload
        QVERIFY(!s2.value().sceneReextracted);       // scene unchanged => cached snapshot
        QVERIFY(s1.value().graphRecompiled);
        QVERIFY(!s2.value().graphRecompiled);        // compiled graph reused

        rig.scene.setLocalTransform(e, Transform::fromTranslation({1, 0, 0}));
        auto s3 = renderToImage(rig, img);
        QVERIFY(s3.value().sceneReextracted);
        QCOMPARE(s3.value().meshUploads, 0u);

        // New content under the same handle (revision bump) uploads again.
        QVERIFY(rig.engine->meshLibrary()
                    ->update(rig.cube, std::make_shared<const TriangleMesh>(primitives::makeBox({1, 1, 1})))
                    .ok());
        auto s4 = renderToImage(rig, img);
        QCOMPARE(s4.value().meshUploads, 1u);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void pipelineCacheIsSavedLoadedAndCorruptionIsIgnored()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("sub/pipelines.bin");   // the directory is created on demand
        gPipelineCachePath = path.toStdString();
        struct Reset { ~Reset() { gPipelineCachePath.clear(); } } reset;

        qint64 savedSize = 0;
        {
            Rig rig;
            EngineBuilder builder;
            builder.addRenderer<MeshRenderer>();
            QVERIFY(setupRig(rig, builder));
            addCube(rig, "c", Entity{});
            Image img;
            QVERIFY(renderToImage(rig, img).ok());
            QCOMPARE(rig.engine->graphics().rhi()->pipelineCacheLoadedBytes(), std::uint64_t{0});   // first run: nothing saved yet
            QVERIFY(rig.engine->graphics().rhi()->savePipelineCache());
            savedSize = QFileInfo(path).size();
            QVERIFY(savedSize > 32);
        }   // destroying the device writes it again
        QVERIFY(QFileInfo(path).size() >= savedSize);
        savedSize = QFileInfo(path).size();

        {   // second run: the saved cache is accepted
            Rig rig;
            EngineBuilder builder;
            builder.addRenderer<MeshRenderer>();
            QVERIFY(setupRig(rig, builder));
            QCOMPARE((qint64)rig.engine->graphics().rhi()->pipelineCacheLoadedBytes(), savedSize);
            addCube(rig, "c", Entity{});
            Image img;
            QVERIFY(renderToImage(rig, img).ok());
            QVERIFY(coveredPixels(img) > 500);
        }

        {   // a corrupt file is ignored (and replaced when the device goes away)
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(QByteArray(200, 'x'));
            f.close();
            Rig rig;
            EngineBuilder builder;
            builder.addRenderer<MeshRenderer>();
            QVERIFY(setupRig(rig, builder));
            QCOMPARE(rig.engine->graphics().rhi()->pipelineCacheLoadedBytes(), std::uint64_t{0});
            addCube(rig, "c", Entity{});
            Image img;
            QVERIFY(renderToImage(rig, img).ok());
            QVERIFY(coveredPixels(img) > 500);
        }
        QVERIFY(QFileInfo(path).size() != 200);
    }

    void asyncPreparationAndUploadThrottleSpreadMeshesOverFrames()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        gAsyncMeshes = true;
        gUploadBytesPerFrame = 1;   // one mesh per frame (the minimum)
        struct Reset { ~Reset() { gAsyncMeshes = false; gUploadBytesPerFrame = 0; } } reset;
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        constexpr int kMeshes = 3;
        for (int i = 0; i < kMeshes; ++i) {
            auto h = rig.engine->meshLibrary()->add(primitives::makeBox({2.0 + i, 2.0 + i, 2.0 + i}));
            QVERIFY(h.ok());
            const Entity e = rig.scene.createEntity("m");
            rig.scene.addComponent<MeshComponent>(e, MeshComponent{h.value()});
            rig.scene.addComponent<MaterialComponent>(e, MaterialComponent{});
            rig.scene.setLocalTransform(e, Transform::fromTranslation({(i - 1) * 6.0, 0, 0}));
        }

        // Frame by frame the meshes appear; the engine keeps asking for frames until all are in.
        int frames = 0;
        std::uint32_t uploads = 0;
        Image img;
        for (; frames < 200; ++frames) {
            auto r = renderToImage(rig, img);
            QVERIFY(r.ok());
            QVERIFY2(r.value().meshUploads <= 1u, "more than one mesh uploaded in a frame");   // the throttle
            uploads += r.value().meshUploads;
            if (!r.value().redrawRequested)
                break;
            QTest::qWait(2);   // let the workers run
        }
        QVERIFY2(frames < 200, "meshes never finished loading");
        QCOMPARE(uploads, (std::uint32_t)kMeshes);
        QCOMPARE(rig.engine->gpuMeshes().pendingCount(), std::size_t{0});
        QVERIFY(rig.engine->gpuMeshes().throttledCount() > 0);
        QVERIFY(coveredPixels(img) > 500);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void gpuMemoryBudgetEvictsMeshesNoFrameIsUsing()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        const Entity a = addCube(rig, "a", Entity{});
        Image img;
        QVERIFY(renderToImage(rig, img).ok());
        auto& cache = rig.engine->gpuMeshes();
        QCOMPARE(cache.residentCount(), std::size_t{1});

        // Room for one box and a little more, but not for a second box.
        const auto shared = rig.engine->sharedResources();
        shared->setBudget(shared->trackedBytes() + cache.residentBytes() / 2);

        auto sphere = rig.engine->meshLibrary()->add(primitives::makeBox({3, 3, 3}));   // same byte size as the cube
        QVERIFY(sphere.ok());
        const Entity b = rig.scene.createEntity("b");
        rig.scene.addComponent<MeshComponent>(b, MeshComponent{sphere.value()});
        rig.scene.addComponent<MaterialComponent>(b, MaterialComponent{});

        // Only the second box is drawn: the first is unused, so it is evicted to make room.
        rig.scene.setVisible(a, false);
        auto s1 = renderToImage(rig, img);
        QVERIFY(s1.ok());
        QCOMPARE(cache.residentCount(), std::size_t{1});
        QCOMPARE(cache.budgetEvictionCount(), std::uint64_t{1});
        QCOMPARE(cache.overBudgetUploadCount(), std::uint64_t{0});
        QVERIFY(coveredPixels(img) > 100);

        // And back: the cube uploads again (an evicted mesh is not lost), evicting the second box.
        rig.scene.setVisible(a, true);
        rig.scene.setVisible(b, false);
        auto s2 = renderToImage(rig, img);
        QVERIFY(s2.ok());
        QCOMPARE(s2.value().meshUploads, 1u);
        QCOMPARE(cache.residentCount(), std::size_t{1});
        QCOMPARE(cache.budgetEvictionCount(), std::uint64_t{2});
        QVERIFY(coveredPixels(img) > 100);

        // Both in the same frame: neither can be evicted, so the budget is exceeded (and reported), not enforced.
        rig.scene.setVisible(b, true);
        QVERIFY(renderToImage(rig, img).ok());
        QCOMPARE(cache.residentCount(), std::size_t{2});
        QCOMPARE(cache.overBudgetUploadCount(), std::uint64_t{1});
        QVERIFY(shared->overBudgetBytes() > 0);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void hiddenEntitiesAndStaleMeshHandlesAreNotDrawn()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        const Entity p = rig.scene.createEntity("p");
        addCube(rig, "c", p);
        Image img;
        QVERIFY(renderToImage(rig, img).ok());
        QVERIFY(coveredPixels(img) > 500);
        rig.scene.setVisible(p, false);
        QVERIFY(renderToImage(rig, img).ok());
        QCOMPARE(coveredPixels(img), 0);
        rig.scene.setVisible(p, true);
        QVERIFY(rig.engine->meshLibrary()->remove(rig.cube)); // the handle is now stale
        auto stats = renderToImage(rig, img);
        QVERIFY(stats.ok());
        QCOMPARE(coveredPixels(img), 0);
        QCOMPARE(stats.value().drawCalls, 0u);
    }

    void wireframeAndTransparencyAndBackfaceCulling()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        const Entity c = addCube(rig, "c", Entity{}, {1, 1, 1, 1});
        Image solid, wire, half;
        QVERIFY(renderToImage(rig, solid).ok());
        const int solidCount = coveredPixels(solid);

        RenderPropertiesComponent rp;
        rp.wireframe = true;
        rig.scene.addComponent<RenderPropertiesComponent>(c, rp);
        QVERIFY(renderToImage(rig, wire).ok());
        if (rig.engine->graphics().capabilities().nonFillPolygonMode) {
            QVERIFY(coveredPixels(wire) < solidCount / 3);
            QVERIFY(coveredPixels(wire) > 20);
        }

        rp.wireframe = false;
        rp.opacity = 0.5f;
        rig.scene.addComponent<RenderPropertiesComponent>(c, rp);
        Image blendedImg;
        QVERIFY(renderToImage(rig, blendedImg).ok());
        const test::Color solidC = test::pixelColor(solid, 64, 64), blended = test::pixelColor(blendedImg, 64, 64);
        QVERIFY(!isBackground(blended));
        QVERIFY(blended.red() < solidC.red() - 40); // darker: mixed with the dark background
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void renderPriorityAndDepthOrdering()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        const Entity near = addCube(rig, "near", Entity{}, {0, 1, 0, 1});
        rig.scene.setLocalTransform(near, Transform::fromTranslation({0, 0, 3}));
        addCube(rig, "far", Entity{}, {1, 0, 0, 1});
        Image img;
        QVERIFY(renderToImage(rig, img).ok());
        const test::Color c = test::pixelColor(img, 64, 64);
        QVERIFY(c.green() > 200 && c.red() < 90); // depth test: nearer cube wins regardless of submission order
    }

    void customExtensionFromAConsumer()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        consumer::install(builder); // component + extractor + renderer + replaced render graph
        QVERIFY(setupRig(rig, builder));

        addCube(rig, "cube", Entity{});
        const Entity lm = rig.scene.createEntity("Landmark"); // application-defined component
        rig.scene.addComponent<consumer::LandmarkComponent>(lm, consumer::LandmarkComponent{1.0f, {1, 1, 0, 1}});
        rig.scene.setLocalTransform(lm, Transform::fromTranslation({0, 0, 3})); // in front of the cube's face
        Image img;
        auto stats = renderToImage(rig, img);
        QVERIFY2(stats.ok(), stats.ok() ? "" : stats.error().message.c_str());
        QCOMPARE(stats.value().passesExecuted, 3u); // opaque, transparent, application overlay pass
        QCOMPARE(stats.value().drawCalls, 2u);      // mesh + landmark
        const test::Color c = test::pixelColor(img, 64, 64);
        QVERIFY(c.red() > 230 && c.green() > 230 && c.blue() < 60); // yellow landmark over the red cube

        // Hidden landmark => extractor skips it.
        rig.scene.setVisible(lm, false);
        QVERIFY(renderToImage(rig, img).ok());
        QVERIFY(test::pixelColor(img, 64, 64).green() < 120);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void defaultPipelineDoesNotDrawApplicationData()
    {
        // Same scene, but with only built-in extensions: landmarks must not appear.
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        const Entity lm = rig.scene.createEntity("Landmark");
        rig.scene.addComponent<consumer::LandmarkComponent>(lm, consumer::LandmarkComponent{});
        Image img;
        QVERIFY(renderToImage(rig, img).ok());
        QCOMPARE(coveredPixels(img), 0);
    }

    void renderGraphCanBeReplacedAtRuntime()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        addCube(rig, "c", Entity{});
        Image img;
        QVERIFY(renderToImage(rig, img).ok());
        QVERIFY(coveredPixels(img) > 500);

        // A graph that only clears: opaque pass without any queue consumer is the
        // cheapest way to build one from public pieces: here, a pass that clears only.
        struct ClearOnly final : IRenderPass {
            ClearOnly(ResourceId c, ResourceId d) : c(c), d(d) {}
            std::string_view name() const override { return "ClearOnly"; }
            void setup(RenderGraphBuilder& b) override { b.write(c); b.write(d); }
            void execute(RenderPassContext& ctx) override { auto s = ctx.beginRenderPass(c, d, LoadOp::Clear); }
            ResourceId c, d;
        };
        RenderGraph g;
        g.addPass<ClearOnly>(g.viewColor(), g.viewDepth());
        QVERIFY(rig.engine->setRenderGraph(std::move(g)).ok());
        auto stats = renderToImage(rig, img);
        QVERIFY(stats.ok());
        QVERIFY(stats.value().graphRecompiled);
        QCOMPARE(coveredPixels(img), 0);
        QCOMPARE(stats.value().passesExecuted, 1u);

        // An invalid graph is rejected and the previous one stays active.
        struct Cyc final : IRenderPass {
            Cyc(const char* n, ResourceId r, ResourceId w) : n(n), r(r), w(w) {}
            std::string_view name() const override { return n; }
            void setup(RenderGraphBuilder& b) override { b.read(r); b.write(w); }
            void execute(RenderPassContext&) override {}
            const char* n; ResourceId r, w;
        };
        RenderGraph bad;
        auto a = bad.createTexture("a", {}), b = bad.createTexture("b", {});
        bad.addPass<Cyc>("p", a, b);
        bad.addPass<Cyc>("q", b, a);
        auto err = rig.engine->setRenderGraph(std::move(bad));
        QVERIFY(!err.ok());
        QCOMPARE(err.error().code, ErrorCode::GraphCycle);
        QVERIFY(renderToImage(rig, img).ok());
    }

    void rendererOverrideRoutesAndDuplicatesAreRejected()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>().addRenderer<CountingRenderer>();
        QVERIFY(setupRig(rig, builder));
        const Entity routed = addCube(rig, "routed", Entity{});
        rig.scene.addComponent<RendererOverrideComponent>(routed, RendererOverrideComponent{RendererId::fromName("test.counting")});
        Image img;
        CountingRenderer::rendered = CountingRenderer::prepared = 0;
        auto stats = renderToImage(rig, img);
        QVERIFY(stats.ok());
        QCOMPARE(CountingRenderer::prepared, 1);
        QCOMPARE(CountingRenderer::rendered, 1);
        QCOMPARE(coveredPixels(img), 0);          // MeshRenderer did NOT also draw it
        QCOMPARE(stats.value().drawCalls, 0u);

        EngineBuilder dup;
        dup.addRenderer<MeshRenderer>().addRenderer<MeshRenderer>();
        auto bad = buildEngine(dup);
        QVERIFY(!bad.ok());
        QCOMPARE(bad.error().code, ErrorCode::Duplicate);
    }

    void multipleViewsShareGpuResources()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        addCube(rig, "c", Entity{});
        const Entity cam2 = rig.scene.createEntity("Camera2");
        rig.scene.addComponent<CameraComponent>(cam2, CameraComponent{});
        rig.scene.setLocalTransform(cam2, Transform::fromTranslation({0, 0, 20}));
        auto t2 = OffscreenTarget::create(rig.engine->graphics(), Size(64, 64));
        QVERIFY(t2.ok());

        Image a, b;
        QVERIFY(renderToImage(rig, a).ok());
        RenderOptions opts;
        opts.readback = [&](Image i) { b = std::move(i); };
        auto stats = rig.engine->render(rig.scene, cam2, RenderTargetInfo::fromOffscreen(*t2.value()), opts);
        QVERIFY(stats.ok());
        QCOMPARE(stats.value().meshUploads, 0u);                   // second view reuses the GPU mesh
        QCOMPARE(rig.engine->gpuMeshes().residentCount(), std::size_t{1});
        QCOMPARE(b.size(), Size(64, 64));
        QVERIFY(coveredPixels(a) / double(a.width * a.height) >
                coveredPixels(b) / double(b.width * b.height)); // farther camera => smaller cube
    }

    // ------------------------------------------------------------ shared GPU resources (ADR-0014)

    void enginesSharingResourcesHoldOneCopyOfAMesh()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        SharedPair p;
        QVERIFY(setupSharedPair(p));
        QVERIFY(p.a->graphics().rhi() == p.b->graphics().rhi());
        QVERIFY(p.a->sharedResources() == p.b->sharedResources());
        QVERIFY(&p.a->gpuMeshes() == &p.b->gpuMeshes());
        QCOMPARE(p.a->sharedResources()->viewCount(), 2);

        // A single engine's accounting is the reference.
        Rig solo;
        EngineBuilder bs;
        bs.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(solo, bs));
        addCube(solo, "c", Entity{});
        const auto soloBase = solo.engine->graphics().trackedGpuBytes();
        Image si;
        QVERIFY(renderToImage(solo, si).ok());
        const auto soloMeshBytes = solo.engine->graphics().trackedGpuBytes() - soloBase;
        QVERIFY(soloMeshBytes > 0);

        const auto base = p.a->graphics().trackedGpuBytes();   // both targets are counted already
        Image ia, ib;
        auto sa = renderPair(*p.a, p.sa, p.ca, *p.ta, ia);
        QVERIFY(sa.ok());
        QCOMPARE(sa.value().meshUploads, 1u);
        auto sb = renderPair(*p.b, p.sb, p.cb, *p.tb, ib);
        QVERIFY(sb.ok());
        QCOMPARE(sb.value().meshUploads, 0u);   // already resident: the second view does not upload
        QCOMPARE(p.a->graphics().trackedGpuBytes() - base, soloMeshBytes);   // one copy, counted once
        QCOMPARE(p.b->graphics().trackedGpuBytes(), p.a->graphics().trackedGpuBytes());
        QCOMPARE(p.a->gpuMeshes().residentCount(), std::size_t{1});
        QCOMPARE(p.a->gpuMeshes().uploadCount(), std::uint64_t{1});
        QVERIFY(test::pixelColor(ia, 64, 64).red() > 200 && test::pixelColor(ia, 64, 64).blue() < 60);
        QVERIFY(test::pixelColor(ib, 64, 64).blue() > 200 && test::pixelColor(ib, 64, 64).red() < 60);
        // Frames keep alternating without further uploads.
        for (int i = 0; i < 3; ++i) {
            QCOMPARE(renderPair(*p.a, p.sa, p.ca, *p.ta, ia).value().meshUploads, 0u);
            QCOMPARE(renderPair(*p.b, p.sb, p.cb, *p.tb, ib).value().meshUploads, 0u);
        }
        QCOMPARE((qulonglong)p.a->graphics().validationMessageCount(), (qulonglong)0);
    }

    void destroyingSharingEnginesInEitherOrderLeavesTheRestWorkingAndFreesEverything()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        for (const bool ownerFirst : {true, false}) {
            SharedPair p;
            QVERIFY(setupSharedPair(p));
            std::shared_ptr<SharedGpuResources> hub = p.a->sharedResources();
            Image ia, ib;
            QVERIFY(renderPair(*p.a, p.sa, p.ca, *p.ta, ia).ok());
            QVERIFY(renderPair(*p.b, p.sb, p.cb, *p.tb, ib).ok());
            QVERIFY(hub->trackedBytes() > 0);

            // Drop one engine (with its target and scene); the survivor keeps rendering, the mesh stays resident.
            std::unique_ptr<Engine>& gone = ownerFirst ? p.a : p.b;
            std::unique_ptr<Engine>& stays = ownerFirst ? p.b : p.a;
            std::unique_ptr<OffscreenTarget>& goneTarget = ownerFirst ? p.ta : p.tb;
            goneTarget.reset();
            gone.reset();
            QCOMPARE(hub->viewCount(), 1);
            QCOMPARE(stays->gpuMeshes().residentCount(), std::size_t{1});
            Image& img = ownerFirst ? ib : ia;
            for (int i = 0; i < 4; ++i) {
                auto stats = ownerFirst ? renderPair(*stays, p.sb, p.cb, *p.tb, img) : renderPair(*stays, p.sa, p.ca, *p.ta, img);
                QVERIFY2(stats.ok(), stats.ok() ? "" : stats.error().message.c_str());
                QCOMPARE(stats.value().meshUploads, 0u);
            }
            QVERIFY(test::pixelColor(img, 64, 64).alpha() == 255 && coveredPixels(img) > 500);
            // A new mesh through the survivor is uploaded and drawn.
            const MeshHandle second = stays->meshLibrary()->add(primitives::makeBox({2, 2, 2})).value();
            Scene& scene = ownerFirst ? p.sb : p.sa;
            const Entity e = scene.createEntity("small");
            scene.addComponent<MeshComponent>(e, MeshComponent{second});
            auto up = ownerFirst ? renderPair(*stays, p.sb, p.cb, *p.tb, img) : renderPair(*stays, p.sa, p.ca, *p.ta, img);
            QVERIFY(up.ok());
            QCOMPARE(up.value().meshUploads, 1u);
            QCOMPARE(stays->gpuMeshes().residentCount(), std::size_t{2});
            QCOMPARE((qulonglong)hub->validationMessageCount(), (qulonglong)0);

            // Dropping the last engine frees every GPU byte MVX tracked (the hub we hold keeps the device alive
            // just long enough to read the counter).
            (ownerFirst ? p.tb : p.ta).reset();
            stays.reset();
            QCOMPARE(hub->viewCount(), 0);
            QCOMPARE(hub->trackedBytes(), std::uint64_t{0});
            QCOMPARE(hub->liveCacheCount(), std::size_t{0});
            QCOMPARE((qulonglong)hub->validationMessageCount(), (qulonglong)0);
            std::weak_ptr<SharedGpuResources> weak = hub;
            hub.reset();
            QVERIFY(weak.expired());   // the owned Vulkan device is gone with the last user
        }
    }

    void aMeshRevisionBumpIsReuploadedOnceAndSeenByAllViews()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        SharedPair p;
        QVERIFY(setupSharedPair(p));
        Image ia, ib;
        QVERIFY(renderPair(*p.a, p.sa, p.ca, *p.ta, ia).ok());
        QVERIFY(renderPair(*p.b, p.sb, p.cb, *p.tb, ib).ok());
        const int smallA = coveredPixels(ia), smallB = coveredPixels(ib);
        QCOMPARE(smallA, smallB);
        const auto uploads = p.a->gpuMeshes().uploadCount();
        const auto bytes = p.a->graphics().trackedGpuBytes();

        // The application replaces the mesh content (same handle, next revision): a bigger box.
        QVERIFY(p.a->meshLibrary()->update(p.cube, std::make_shared<TriangleMesh>(primitives::makeBox({6, 6, 6}))).ok());
        auto sb = renderPair(*p.b, p.sb, p.cb, *p.tb, ib);   // b happens to draw first this time
        QVERIFY(sb.ok());
        QCOMPARE(sb.value().meshUploads, 1u);
        auto sa = renderPair(*p.a, p.sa, p.ca, *p.ta, ia);
        QVERIFY(sa.ok());
        QCOMPARE(sa.value().meshUploads, 0u);   // a picks up the copy b uploaded
        QCOMPARE(p.a->gpuMeshes().uploadCount(), uploads + 1);
        QCOMPARE(p.a->gpuMeshes().residentCount(), std::size_t{1});
        QVERIFY(coveredPixels(ia) > smallA * 2);   // both views show the new geometry
        QCOMPARE(coveredPixels(ia), coveredPixels(ib));
        QCOMPARE(p.a->graphics().trackedGpuBytes(), bytes);   // same vertex count; the stale copy was released, nothing leaked
        QCOMPARE((qulonglong)p.a->graphics().validationMessageCount(), (qulonglong)0);
    }

    void enginesWithDifferentProvidersDoNotShareMeshes()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        SharedPair p;
        QVERIFY(setupSharedPair(p));
        EngineBuilder bc;
        bc.shareResourcesWith(*p.a).setMeshProvider(std::make_shared<MeshLibrary>()).addRenderer<MeshRenderer>();
        auto c = buildEngine(bc);
        QVERIFY(c.ok());
        QVERIFY(&c.value()->gpuMeshes() != &p.a->gpuMeshes());   // handles of another provider mean something else
        QVERIFY(c.value()->graphics().rhi() == p.a->graphics().rhi());
    }

    void adoptedContextIsNotDestroyedByTheEngine()
    {
        MVX_CONTEXT_OR_SKIP(host);
        rhi::Device* hostRhi = host->rhi();
        Image img;
        {
            EngineBuilder builder;
            builder.useExternalContext(test::nativeHandles(*host)).addRenderer<MeshRenderer>();
            auto e = buildEngine(builder);
            QVERIFY2(e.ok(), e.ok() ? "" : e.error().message.c_str());
            auto engine = std::move(e).value();
            QVERIFY(!engine->graphics().ownsDevice());
            auto target = OffscreenTarget::create(engine->graphics(), Size(64, 64));
            QVERIFY(target.ok());
            Scene scene;
            const Entity cam = scene.createEntity("cam");
            scene.addComponent<CameraComponent>(cam, CameraComponent{});
            scene.setLocalTransform(cam, Transform::fromTranslation({0, 0, 10}));
            auto mesh = engine->meshLibrary()->add(primitives::makeBox({4, 4, 4})).value();
            const Entity c = scene.createEntity("c");
            scene.addComponent<MeshComponent>(c, MeshComponent{mesh});
            RenderOptions o;
            o.readback = [&](Image i) { img = std::move(i); };
            QVERIFY(engine->render(scene, cam, RenderTargetInfo::fromOffscreen(*target.value()), o).ok());
            QVERIFY(coveredPixels(img) > 100);
        } // engine + its target destroyed; the host device must survive
        auto buf = adopt(hostRhi->newBuffer(rhi::Buffer::Immutable, rhi::Buffer::VertexBuffer, 64));
        QVERIFY(buf->create());
        QCOMPARE((qulonglong)host->validationMessageCount(), (qulonglong)0);
    }

    void twoEnginesCoexistIndependently()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig a, b;
        EngineBuilder ba, bb;
        ba.addRenderer<MeshRenderer>();
        bb.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(a, ba));
        QVERIFY(setupRig(b, bb));
        addCube(a, "c", Entity{}, {1, 0, 0, 1});
        addCube(b, "c", Entity{}, {0, 0, 1, 1});
        Image ia, ib;
        QVERIFY(renderToImage(a, ia).ok());
        QVERIFY(renderToImage(b, ib).ok());
        QVERIFY(test::pixelColor(ia, 64, 64).red() > 200);
        QVERIFY(test::pixelColor(ib, 64, 64).blue() > 200);
        QVERIFY(a.engine->graphics().rhi() != b.engine->graphics().rhi());
    }

    void gpuResourcesCanBeReleasedAndRestored()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        addCube(rig, "c", Entity{});
        Image img;
        QVERIFY(renderToImage(rig, img).ok());
        rig.engine->releaseGpuResources();
        QCOMPARE(rig.engine->gpuMeshes().residentCount(), std::size_t{0});
        QCOMPARE(renderToImage(rig, img).error().code, ErrorCode::NotInitialized);
        rig.engine->restoreGpuResources();
        auto stats = renderToImage(rig, img);
        QVERIFY(stats.ok());
        QCOMPARE(stats.value().meshUploads, 1u); // CPU asset survived, GPU copy was rebuilt
        QVERIFY(coveredPixels(img) > 500);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void cameraErrorsAreReported()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        Image img;
        const Entity notACamera = rig.scene.createEntity("x");
        auto r = renderToImage(rig, img, &notACamera);
        QVERIFY(!r.ok());
        QCOMPARE(r.error().code, ErrorCode::InvalidEntity);
        QCOMPARE(renderToImage(rig, img).ok(), true); // the engine is still usable afterwards
    }

    void shadingModelsChangeThePixels()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        const Entity cube = addCube(rig, "Cube", {}, {0.2f, 0.4f, 0.8f, 1});
        Image lit, unlit, normals;
        QVERIFY(renderToImage(rig, lit).ok());
        auto setShading = [&](ShadingModel sm) {
            QVERIFY(rig.scene.patchComponent<MaterialComponent>(cube, [&](MaterialComponent& m) { m.shading = sm; }));
        };
        setShading(ShadingModel::Unlit);
        QVERIFY(renderToImage(rig, unlit).ok());
        const test::Color u = test::pixelColor(unlit, 64, 64);
        QVERIFY(std::abs(u.redF() - 0.2) < 0.02 && std::abs(u.greenF() - 0.4) < 0.02 && std::abs(u.blueF() - 0.8) < 0.02);
        const test::Color l = test::pixelColor(lit, 64, 64);
        QVERIFY2(l != u, "lit and unlit must differ");

        setShading(ShadingModel::Normals);
        QVERIFY(renderToImage(rig, normals).ok());
        const test::Color n = test::pixelColor(normals, 64, 64); // the +Z face looks at the camera: (0,0,1) -> (0.5,0.5,1)
        QVERIFY(std::abs(n.redF() - 0.5) < 0.03 && std::abs(n.greenF() - 0.5) < 0.03 && n.blueF() > 0.95);

        setShading(ShadingModel::Flat);
        Image flat;
        QVERIFY(renderToImage(rig, flat).ok());
        QVERIFY(coveredPixels(flat) > 500);
        QVERIFY(test::pixelColor(flat, 64, 64).blue() > 100);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void clipPlanesCutGeometry()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        addCube(rig, "Cube", {});
        Image full, clipped, empty;
        QVERIFY(renderToImage(rig, full).ok());
        const double cx = centroidX(full);

        // keep x >= 0: the left half of the cube disappears, the centroid moves right
        RenderOptions opts;
        opts.clipPlanes.push_back({{1, 0, 0}, 0.0f});
        opts.readback = [&](Image i) { clipped = std::move(i); };
        QVERIFY(rig.engine->render(rig.scene, rig.camera, RenderTargetInfo::fromOffscreen(*rig.target), opts).ok());
        QVERIFY(coveredPixels(clipped) < coveredPixels(full) * 0.6);
        QVERIFY(coveredPixels(clipped) > coveredPixels(full) * 0.4);
        QVERIFY(centroidX(clipped) > cx + 4);

        // a plane that excludes everything
        opts.clipPlanes = {{{0, 0, 1}, -100.0f}};
        opts.readback = [&](Image i) { empty = std::move(i); };
        QVERIFY(rig.engine->render(rig.scene, rig.camera, RenderTargetInfo::fromOffscreen(*rig.target), opts).ok());
        QCOMPARE(coveredPixels(empty), 0);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void multisampledTargetResolvesAcrossPasses()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        const bool has4 = test::supportsSamples(probe->rhi(), 4);
        probe.reset();
        if (!has4)
            QSKIP("4x MSAA is not supported by this device");

        auto edgePixels = [](const Image& img) { // pixels that are neither background nor the solid red
            int n = 0;
            for (int y = 0; y < img.height; ++y)
                for (int x = 0; x < img.width; ++x) {
                    const test::Color c = test::pixelColor(img, x, y);
                    if (!isBackground(c) && !(c.red() > 250 && c.green() < 5 && c.blue() < 5))
                        ++n;
                }
            return n;
        };
        auto scene = [](Rig& rig) {
            const Entity e = addCube(rig, "Cube", {}, {1, 0, 0, 1});
            rig.scene.patchComponent<MaterialComponent>(e, [](MaterialComponent& m) { m.shading = ShadingModel::Unlit; });
            rig.scene.setLocalTransform(e, Transform::fromTranslation({0, 0, 0}));
            Transform t = rig.scene.getLocalTransform(e);
            t.rotation = quatFromAxisAngle({0, 0, 1}, radians(30.0));
            rig.scene.setLocalTransform(e, t);
        };

        Image plain, msaa;
        {
            Rig rig;
            EngineBuilder builder;
            builder.addRenderer<MeshRenderer>();
            QVERIFY(setupRig(rig, builder));
            scene(rig);
            QVERIFY(renderToImage(rig, plain).ok());
        }
        {
            Rig rig;
            EngineBuilder builder;
            builder.addRenderer<MeshRenderer>();
            QVERIFY(setupRig(rig, builder, Size(128, 128), 4));
            QCOMPARE(rig.target->sampleCount(), 4);
            scene(rig);
            // a transparent cube in the second (load) pass must still blend over the opaque one
            const Entity glass = addCube(rig, "Glass", {}, {0, 1, 0, 1});
            rig.scene.patchComponent<MaterialComponent>(glass, [](MaterialComponent& m) {
                m.shading = ShadingModel::Unlit;
                m.opacity = 0.5f;
            });
            rig.scene.setLocalTransform(glass, Transform::fromTranslation({0, 0, 3}));
            auto stats = renderToImage(rig, msaa);
            QVERIFY2(stats.ok(), stats.ok() ? "" : stats.error().message.c_str());
            QCOMPARE(stats.value().drawCalls, 2u);
            const test::Color c = test::pixelColor(msaa, 64, 64); // 50% green over red
            QVERIFY(c.red() > 100 && c.red() < 160 && c.green() > 100 && c.green() < 160);
            QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
        }
        QVERIFY2(edgePixels(plain) < 8, "the non-MSAA render should have hard edges");

        // the same opaque scene, MSAA: smoothed edges
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder, Size(128, 128), 4));
        scene(rig);
        Image smooth;
        QVERIFY(renderToImage(rig, smooth).ok());
        QVERIFY2(edgePixels(smooth) > 40, "MSAA should produce blended edge pixels");
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void gpuPickingReturnsTheVisibleEntity()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));
        const Entity a = addCube(rig, "A", {});
        const Entity b = addCube(rig, "B", {});
        const Entity behind = addCube(rig, "Behind", {});
        rig.scene.setLocalTransform(a, Transform::fromTranslation({-2.5, 0, 0}));
        rig.scene.setLocalTransform(b, Transform::fromTranslation({2.5, 0, 0}));
        rig.scene.setLocalTransform(behind, Transform::fromTranslation({2.5, 0, -6}));

        auto pick = [&](int x, int y, std::uint32_t layers = 0xFFFFFFFFu, std::vector<ClipPlane> clip = {}) {
            PickOptions o;
            o.viewport = Size(128, 128);
            o.pixel = Point(x, y);
            o.layerMask = layers;
            o.clipPlanes = std::move(clip);
            auto r = rig.engine->pick(rig.engine->extract(rig.scene), rig.camera, o);
            if (!r.ok())
                qWarning() << QString::fromStdString(r.error().message);
            return r;
        };
        auto r = pick(30, 64);
        QVERIFY(r.ok() && r.value().has_value());
        QCOMPARE(*r.value(), a);
        r = pick(100, 64);
        QVERIFY(r.ok() && r.value().has_value());
        QCOMPARE(*r.value(), b); // the nearer of the two cubes on that ray
        // the hit point comes from the GPU: on the camera-facing face (z = 2) of the picked cube
        {
            PickOptions o;
            o.viewport = Size(128, 128);
            o.pixel = Point(30, 64);
            auto p = rig.engine->pickPoint(rig.engine->extract(rig.scene), rig.camera, o);
            QVERIFY(p.ok() && p.value().has_value());
            QCOMPARE(p.value()->entity, a);
            QVERIFY2(std::abs(p.value()->position.z - 2.0) < 1e-3, "front face of the 4x4x4 cube");
            QVERIFY(p.value()->position.x > -4.5 && p.value()->position.x < -0.5);
            QVERIFY(std::abs(p.value()->position.y) < 2.0);
            // the same pixel of a mirrored scene lands on the other side
            o.pixel = Point(100, 64);
            p = rig.engine->pickPoint(rig.engine->extract(rig.scene), rig.camera, o);
            QVERIFY(p.ok() && p.value().has_value());
            QVERIFY(p.value()->position.x > 0.5 && p.value()->position.x < 4.5);
        }
        r = pick(64, 64);
        QVERIFY(r.ok());
        QVERIFY2(!r.value().has_value(), "the gap between the cubes is empty");
        r = pick(500, 64);
        QVERIFY(r.ok() && !r.value().has_value()); // outside the viewport

        // layers: put A on layer 2 and exclude it
        QVERIFY(rig.scene.addComponent<RenderLayerComponent>(a, RenderLayerComponent{2u}));
        r = pick(30, 64, 1u);
        QVERIFY(r.ok() && !r.value().has_value());
        r = pick(30, 64, 2u);
        QVERIFY(r.ok() && r.value().has_value() && *r.value() == a);
        // clipping removes A (keep x >= 0)
        r = pick(30, 64, 0xFFFFFFFFu, {{{1, 0, 0}, 0.0f}});
        QVERIFY(r.ok() && !r.value().has_value());

        // vertical placement: the image's top row belongs to the entity with larger y
        rig.scene.setLocalTransform(a, Transform::fromTranslation({0, 2.5, 0}));
        rig.scene.setLocalTransform(b, Transform::fromTranslation({0, -2.5, 0}));
        r = pick(64, 30);
        QVERIFY(r.ok() && r.value().has_value());
        QCOMPARE(*r.value(), a);
        r = pick(64, 100);
        QVERIFY(r.ok() && r.value().has_value());
        QCOMPARE(*r.value(), b);

        // what is picked is what is rendered
        Image img;
        QVERIFY(renderToImage(rig, img).ok());
        QVERIFY(!isBackground(test::pixelColor(img, 64, 30)));
        QVERIFY(!isBackground(test::pixelColor(img, 64, 100)));
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void weightedBlendedTransparencyIsOrderIndependent()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        struct Reset { ~Reset() { gTransparency = TransparencyMode::Sorted; } } reset;
        gTransparency = TransparencyMode::WeightedBlended;
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder));

        auto unlit = [&](const char* name, Vec4f color, float opacity, double z, double x = 0) {
            const Entity e = addCube(rig, name, {}, color);
            rig.scene.patchComponent<MaterialComponent>(e, [&](MaterialComponent& m) {
                m.shading = ShadingModel::Unlit;
                m.opacity = opacity;
            });
            rig.scene.setLocalTransform(e, Transform::fromTranslation({x, 0, z}));
            return e;
        };
        unlit("Wall", {0, 0, 1, 1}, 1.0f, -6);
        const Entity red = unlit("Red", {1, 0, 0, 1}, 0.5f, 2);
        const Entity green = unlit("Green", {0, 1, 0, 1}, 0.5f, 0);

        Image img;
        auto stats = renderToImage(rig, img);
        QVERIFY2(stats.ok(), stats.ok() ? "" : stats.error().message.c_str());
        QCOMPARE(stats.value().passesExecuted, 4u);
        // coverage 1 - 0.5*0.5 = 0.75, average colour (0.5, 0.5, 0), over the blue wall
        auto near = [](const test::Color& c, double r, double g, double b) {
            return std::abs(c.redF() - r) < 0.05 && std::abs(c.greenF() - g) < 0.05 && std::abs(c.blueF() - b) < 0.05;
        };
        test::Color c = test::pixelColor(img, 64, 64);
        QVERIFY2(near(c, 0.375, 0.375, 0.25), qPrintable(c.name()));

        // swapping the depth order does not change the result
        rig.scene.setLocalTransform(red, Transform::fromTranslation({0, 0, 0}));
        rig.scene.setLocalTransform(green, Transform::fromTranslation({0, 0, 2}));
        QVERIFY(renderToImage(rig, img).ok());
        c = test::pixelColor(img, 64, 64);
        QVERIFY2(near(c, 0.375, 0.375, 0.25), qPrintable(c.name()));

        // translucent geometry behind opaque geometry stays hidden (depth is tested)
        rig.scene.setLocalTransform(red, Transform::fromTranslation({0, 0, -10}));
        rig.scene.setLocalTransform(green, Transform::fromTranslation({40, 0, 0}));
        QVERIFY(renderToImage(rig, img).ok());
        c = test::pixelColor(img, 64, 64);
        QVERIFY2(near(c, 0, 0, 1), qPrintable(c.name()));
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void depthPeelingMatchesSortedBlendingAndIsLayerLimited()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        struct Reset {
            ~Reset()
            {
                gTransparency = TransparencyMode::Sorted;
                gPeelLayers = 4;
            }
        } reset;

        // Three non-intersecting translucent unlit cubes behind each other plus an opaque wall.
        auto build = [](Rig& rig) {
            auto cube = [&](const char* name, Vec4f color, float opacity, double z) {
                const Entity e = addCube(rig, name, {}, color);
                rig.scene.patchComponent<MaterialComponent>(e, [&](MaterialComponent& m) {
                    m.shading = ShadingModel::Unlit;
                    m.opacity = opacity;
                });
                rig.scene.setLocalTransform(e, Transform::fromTranslation({0, 0, z}));
            };
            cube("Wall", {0, 0, 1, 1}, 1.0f, -12);
            cube("Far", {0, 1, 0, 1}, 0.5f, -5);
            cube("Mid", {1, 1, 0, 1}, 0.4f, 0);
            cube("Near", {1, 0, 0, 1}, 0.5f, 5);
        };
        auto centre = [](Rig& rig, Image& img) {
            QVERIFY(renderToImage(rig, img).ok());
            QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
        };

        Image sorted, peeled, twoLayers;
        {
            Rig rig;
            EngineBuilder builder;
            builder.addRenderer<MeshRenderer>();
            QVERIFY(setupRig(rig, builder));
            build(rig);
            centre(rig, sorted);
        }
        {
            gTransparency = TransparencyMode::DepthPeeling;
            gPeelLayers = 4;
            Rig rig;
            EngineBuilder builder;
            builder.addRenderer<MeshRenderer>();
            QVERIFY(setupRig(rig, builder));
            build(rig);
            Image img;
            auto stats = renderToImage(rig, img);
            QVERIFY2(stats.ok(), stats.ok() ? "" : stats.error().message.c_str());
            QCOMPARE(stats.value().passesExecuted, 3u);
            QCOMPARE(stats.value().drawCalls, 1u + 4u * 3u); // wall once, three translucent cubes in each of 4 layers
            peeled = img;
            QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
        }
        auto close = [](const test::Color& a, const test::Color& b, int tol) {
            return std::abs(a.red() - b.red()) <= tol && std::abs(a.green() - b.green()) <= tol &&
                   std::abs(a.blue() - b.blue()) <= tol;
        };
        const test::Color s = test::pixelColor(sorted, 64, 64), p = test::pixelColor(peeled, 64, 64);
        QVERIFY2(close(s, p, 4), qPrintable(s.name() + " vs " + p.name()));

        // with two layers the farthest translucent cube is dropped: the pixel changes
        {
            gPeelLayers = 2;
            Rig rig;
            EngineBuilder builder;
            builder.addRenderer<MeshRenderer>();
            QVERIFY(setupRig(rig, builder));
            build(rig);
            centre(rig, twoLayers);
        }
        QVERIFY(!close(s, test::pixelColor(twoLayers, 64, 64), 10));
    }

    void depthPeelingFallsBackToSortedOnMultisampledTargets()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        const bool has4 = test::supportsSamples(probe->rhi(), 4);
        probe.reset();
        if (!has4)
            QSKIP("4x MSAA is not supported by this device");
        struct Reset { ~Reset() { gTransparency = TransparencyMode::Sorted; } } reset;
        gTransparency = TransparencyMode::DepthPeeling;
        Rig rig;
        EngineBuilder builder;
        builder.addRenderer<MeshRenderer>();
        QVERIFY(setupRig(rig, builder, Size(128, 128), 4));
        const Entity e = addCube(rig, "Glass", {}, {1, 0, 0, 1});
        rig.scene.patchComponent<MaterialComponent>(e, [](MaterialComponent& m) { m.opacity = 0.5f; });
        Image img;
        auto stats = renderToImage(rig, img);
        QVERIFY2(stats.ok(), stats.ok() ? "" : stats.error().message.c_str());
        QCOMPARE(stats.value().drawCalls, 1u);                 // drawn once by the sorted transparent pass
        QVERIFY(coveredPixels(img) > 500);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    // ---- unified transparency: the renderer-facing API -------------------------------------------------------------------
    void aRendererJoinsEveryTransparencyModeThroughSubmitTranslucent()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        struct Reset { ~Reset() { gTransparency = TransparencyMode::Sorted; gPeelLayers = 4; } } reset;
        struct Expect {
            TransparencyMode mode;
            std::vector<RangeProbe::Call> calls;
            bool withGlass;
        };
        using C = RangeProbe::Call;
        const std::vector<Expect> expectations = {
            // Sorted: one draw in the sorted queue, no bounds
            {TransparencyMode::Sorted, {C{true, false, false, true}}, false},
            // WeightedBlended: one draw into the accumulation targets
            {TransparencyMode::WeightedBlended, {C{true, false, false, true}}, false},
            // DepthPeeling without translucent meshes: one slab over the whole ray
            {TransparencyMode::DepthPeeling, {C{true, false, false, true}}, false},
            // DepthPeeling with translucent meshes (2 layers): slabs back to front, the nearest one is the last
            {TransparencyMode::DepthPeeling,
             {C{true, true, false, false}, C{true, true, true, false}, C{true, false, true, true}},
             true},
        };
        for (const Expect& expect : expectations) {
            gTransparency = expect.mode;
            gPeelLayers = 2;
            Rig rig;
            EngineBuilder builder;
            builder.addRenderer<MeshRenderer>();
            auto probeRenderer = std::make_unique<RangeProbe>();
            RangeProbe* renderer = probeRenderer.get();
            builder.addRenderer(std::move(probeRenderer));
            QVERIFY(setupRig(rig, builder));
            if (expect.withGlass) {
                const Entity e = addCube(rig, "Glass", {}, {1, 0, 0, 1});
                rig.scene.patchComponent<MaterialComponent>(e, [](MaterialComponent& m) { m.opacity = 0.5f; });
            }
            Image img;
            auto stats = renderToImage(rig, img);
            QVERIFY2(stats.ok(), stats.ok() ? "" : stats.error().message.c_str());
            QCOMPARE(renderer->mode, expect.mode);
            QVERIFY(renderer->depthAvailable);
            QCOMPARE(renderer->oitRenderPass, expect.mode == TransparencyMode::WeightedBlended);
            QCOMPARE(renderer->peelRenderPass, expect.mode == TransparencyMode::DepthPeeling);
            QVERIFY2(renderer->calls == expect.calls,
                     qPrintable(QString("mode %1: %2 draws").arg(int(expect.mode)).arg(renderer->calls.size())));
            QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
        }
    }

    void unsupportedTransparencyModesReportSortedToRenderers()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        const bool has4 = test::supportsSamples(probe->rhi(), 4);
        probe.reset();
        if (!has4)
            QSKIP("4x MSAA is not supported by this device");
        struct Reset { ~Reset() { gTransparency = TransparencyMode::Sorted; } } reset;
        gTransparency = TransparencyMode::DepthPeeling;
        Rig rig;
        EngineBuilder builder;
        auto probeRenderer = std::make_unique<RangeProbe>();
        RangeProbe* renderer = probeRenderer.get();
        builder.addRenderer(std::move(probeRenderer));
        QVERIFY(setupRig(rig, builder, Size(128, 128), 4));
        Image img;
        QVERIFY(renderToImage(rig, img).ok());
        QCOMPARE(renderer->mode, TransparencyMode::Sorted);              // multisampled target: the engine falls back
        QVERIFY(renderer->depthAvailable);                               // the multisampled depth is resolved for sampling
        QCOMPARE(renderer->calls.size(), std::size_t(1));
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }
};

QTEST_GUILESS_MAIN(TstEngine)
#include "tst_engine.moc"
