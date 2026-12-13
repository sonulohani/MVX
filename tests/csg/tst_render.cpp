// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// End-to-end GPU CSG tests on a real Vulkan device (skipped without one). The camera is orthographic
// (160 mm tall, 128 px => 0.8 px/mm) looking down -Z from z = 300, so image x = 64 + 0.8 * world x and
// image y = 64 - 0.8 * world y.

#include <QtTest>

#include <GpuTestSupport.hpp>

#include <mvx/csg/CsgRenderer.hpp>
#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/rendering/MeshRenderer.hpp>

using namespace mvx;

namespace {

constexpr Vec4f kRed{0.9f, 0.1f, 0.1f, 1}, kGreen{0.1f, 0.9f, 0.1f, 1}, kBlue{0.1f, 0.1f, 0.9f, 1};

struct Rig {
    std::shared_ptr<MeshLibrary> lib = std::make_shared<MeshLibrary>();
    std::unique_ptr<Engine> engine;
    std::unique_ptr<OffscreenTarget> target;
    CsgRenderer* csgRenderer = nullptr;
    Scene scene;
    Entity camera;
    MeshHandle box40, box20, box10, plate, sphere20, sphere12, column;
};

bool setupRig(Rig& rig, int samples = 1, int fragments = csg::kDefaultFragmentsPerPixel,
              int layers = csg::kDefaultLayers, int size = 128)
{
    EngineConfig cfg;
    cfg.graphics = test::testGraphicsConfig();
    EngineBuilder builder;
    builder.setConfig(cfg).setLogger(test::testLog().logger()).setMeshProvider(rig.lib);
    builder.addSceneExtractor(csgSceneExtractor(rig.lib));
    builder.addRenderer<MeshRenderer>();
    auto csgRenderer = std::make_unique<CsgRenderer>();
    rig.csgRenderer = csgRenderer.get();
    builder.addRenderer(std::move(csgRenderer));
    builder.setRenderGraph(makeCsgRenderGraph());
    auto e = builder.build();
    if (!e) {
        qWarning() << QString::fromStdString(e.error().message);
        return false;
    }
    rig.engine = std::move(e).value();
    auto t = OffscreenTarget::create(rig.engine->graphics(), Size(size, size), rhi::Texture::RGBA8, samples);
    if (!t)
        return false;
    rig.target = std::move(t).value();

    rig.camera = rig.scene.createEntity("Camera");
    CameraComponent cam;
    cam.projection = CameraComponent::Projection::Orthographic;
    cam.orthoHeight = 160.0;
    cam.nearPlane = 1.0;
    cam.farPlane = 1000.0;
    rig.scene.addComponent<CameraComponent>(rig.camera, cam);
    rig.scene.setLocalTransform(rig.camera, Transform::fromTranslation({0, 0, 300}));

    CsgSettingsComponent settings;
    settings.fragmentsPerPixel = fragments;
    settings.maxLayers = layers;
    rig.scene.addComponent<CsgSettingsComponent>(rig.scene.createEntity("Settings"), settings);

    rig.box40 = rig.lib->add(primitives::makeBox({40, 40, 40})).value();
    rig.box20 = rig.lib->add(primitives::makeBox({20, 20, 20})).value();
    rig.box10 = rig.lib->add(primitives::makeBox({10, 10, 10})).value();
    rig.plate = rig.lib->add(primitives::makeBox({8, 8, 60})).value();   // a through-hole tool for box40
    rig.column = rig.lib->add(primitives::makeBox({20, 20, 60})).value();
    rig.sphere20 = rig.lib->add(primitives::makeSphere(20.0, 48, 24)).value();
    rig.sphere12 = rig.lib->add(primitives::makeSphere(12.0, 48, 24)).value();
    return true;
}

struct Op {
    CsgComponent csg;
    MeshHandle mesh;
    Vec3 pos;
    Vec4f color = kRed;
    float opacity = 1.0f;
};

Entity addOp(Rig& rig, const Op& op)
{
    const Entity e = rig.scene.createEntity("op");
    rig.scene.addComponent<MeshComponent>(e, MeshComponent{op.mesh});
    rig.scene.addComponent<CsgComponent>(e, op.csg);
    MaterialComponent m;
    m.baseColor = op.color;
    m.opacity = op.opacity;
    rig.scene.addComponent<MaterialComponent>(e, m);
    rig.scene.setLocalTransform(e, Transform::fromTranslation(op.pos));
    return e;
}

Entity addBase(Rig& rig, std::uint32_t id, MeshHandle mesh, Vec3 pos = {}, Vec4f color = kRed, float opacity = 1.0f,
               CsgSurfaceMode mode = CsgSurfaceMode::Front)
{
    CsgComponent c;
    c.role = CsgRole::Base;
    c.instanceId = id;
    c.surfaceMode = mode;
    return addOp(rig, {c, mesh, pos, color, opacity});
}

Entity addTool(Rig& rig, CsgRole role, std::uint32_t target, MeshHandle mesh, Vec3 pos, Vec4f color = kGreen,
               bool flag = false)
{
    CsgComponent c;
    c.role = role;
    c.targetId = target;
    c.colorCutFaces = role == CsgRole::Subtract && flag;
    c.paintInside = role == CsgRole::Paint && flag;
    return addOp(rig, {c, mesh, pos, color});
}

Result<FrameStats> renderTo(Rig& rig, Image& out)
{
    RenderOptions opts;
    opts.readback = [&](Image img) { out = std::move(img); };
    return rig.engine->render(rig.scene, rig.camera, RenderTargetInfo::fromOffscreen(*rig.target), opts);
}

Image render(Rig& rig)
{
    Image img;
    auto stats = renderTo(rig, img);
    if (!stats.ok())
        qWarning() << QString::fromStdString(stats.error().message);
    return img;
}

test::Color at(const Image& img, double xMm, double yMm = 0.0)
{
    return test::pixelColor(img, static_cast<int>(64 + 0.8 * xMm), static_cast<int>(64 - 0.8 * yMm));
}

bool isBackground(const test::Color& c)
{
    return std::abs(c.redF() - 0.08) < 0.03 && std::abs(c.greenF() - 0.09) < 0.03 && std::abs(c.blueF() - 0.11) < 0.03;
}

/// 'r', 'g', 'b' for a clearly dominant channel, 'x' for the background, '?' otherwise (grey, mixed).
char dominant(const test::Color& c)
{
    if (isBackground(c))
        return 'x';
    const int r = c.red(), g = c.green(), b = c.blue();
    if (r > g + 60 && r > b + 60)
        return 'r';
    if (g > r + 60 && g > b + 60)
        return 'g';
    if (b > r + 60 && b > g + 60)
        return 'b';
    return '?';
}

#define VERIFY_RIG(rig, ...)                                                                    \
    MVX_CONTEXT_OR_SKIP(probe_);                                                                \
    probe_.reset();                                                                             \
    QVERIFY(setupRig(rig __VA_OPT__(,) __VA_ARGS__))

#define COMPARE_COLOR(pixel, expected) \
    QVERIFY2(dominant(pixel) == (expected), qPrintable(QStringLiteral("got %1 (%2,%3,%4)").arg(dominant(pixel)).arg((pixel).red()).arg((pixel).green()).arg((pixel).blue())))

} // namespace

class TstGpuCsg : public QObject {
    Q_OBJECT
private slots:
    // ---- base only -------------------------------------------------------------------------
    void baseWithoutToolsRenders()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        const Image img = render(rig);
        COMPARE_COLOR(at(img, 0), 'r');
        COMPARE_COLOR(at(img, 15, 15), 'r');
        COMPARE_COLOR(at(img, 30), 'x');
        QVERIFY(rig.csgRenderer->active());
        QVERIFY(rig.csgRenderer->storageBytes() > 0);
    }
    void sceneWithoutCsgOnlyDrawsOrdinaryMeshes()
    {
        Rig rig;
        VERIFY_RIG(rig);
        const Entity e = rig.scene.createEntity("plain");
        rig.scene.addComponent<MeshComponent>(e, MeshComponent{rig.box40});
        const Image img = render(rig);
        QVERIFY(!isBackground(at(img, 0)));
        QVERIFY(!rig.csgRenderer->active());
    }

    // ---- subtraction ------------------------------------------------------------------------
    void throughHoleShowsTheBackground()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        addTool(rig, CsgRole::Subtract, 1, rig.column, {0, 0, 0});
        const Image img = render(rig);
        COMPARE_COLOR(at(img, 0), 'x');   // removed: nothing remains along the ray
        COMPARE_COLOR(at(img, 15), 'r');
        COMPARE_COLOR(at(img, 0, 15), 'r');
    }
    void cutFacesUseTheBaseColourByDefaultAndTheToolColourOnRequest()
    {
        for (const bool coloured : {false, true}) {
            Rig rig;
            VERIFY_RIG(rig);
            addBase(rig, 1, rig.box40);
            // a pocket: the tool starts in front of the base and ends inside it
            addTool(rig, CsgRole::Subtract, 1, rig.box20, {0, 0, 20}, kGreen, coloured);
            const Image img = render(rig);
            COMPARE_COLOR(at(img, 0), coloured ? 'g' : 'r');
            COMPARE_COLOR(at(img, 15), 'r');
        }
    }
    void unionOfSeveralSubtractTools()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        addTool(rig, CsgRole::Subtract, 1, rig.plate, {-10, 0, 0});
        addTool(rig, CsgRole::Subtract, 1, rig.plate, {10, 0, 0});
        addTool(rig, CsgRole::Subtract, 1, rig.plate, {9, 0, 0}); // overlaps the second one
        const Image img = render(rig);
        COMPARE_COLOR(at(img, -10), 'x');
        COMPARE_COLOR(at(img, 10), 'x');
        COMPARE_COLOR(at(img, 0), 'r');
        COMPARE_COLOR(at(img, 17), 'r');
    }
    void curvedOperands()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.sphere20);
        addTool(rig, CsgRole::Subtract, 1, rig.sphere12, {0, 0, 20}, kGreen, true);
        const Image img = render(rig);
        COMPARE_COLOR(at(img, 0), 'g');   // the bowl's cut face
        COMPARE_COLOR(at(img, 17), 'r');
    }
    void invisibleToolsAreInactive()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        const Entity tool = addTool(rig, CsgRole::Subtract, 1, rig.column, {0, 0, 0});
        rig.scene.setVisible(tool, false);
        COMPARE_COLOR(at(render(rig), 0), 'r');
        rig.scene.setVisible(tool, true);
        COMPARE_COLOR(at(render(rig), 0), 'x');
    }

    // ---- paint ------------------------------------------------------------------------------
    void paintColoursTheSurfaceInsideTheTool()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        addTool(rig, CsgRole::Paint, 1, rig.box20, {0, 0, 20}, kBlue);   // contains the front face patch
        const Image img = render(rig);
        COMPARE_COLOR(at(img, 0), 'b');
        COMPARE_COLOR(at(img, 15), 'r');
    }
    void paintOutsideTheSurfaceDoesNothing()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        addTool(rig, CsgRole::Paint, 1, rig.box20, {0, 0, -5}, kBlue);   // z in [-15, 5]: the front face (z = 20) is outside
        COMPARE_COLOR(at(render(rig), 0), 'r');
    }
    void subtractionTakesPrecedenceOverPaint()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        const MeshHandle huge = rig.lib->add(primitives::makeBox({80, 80, 80})).value();
        addTool(rig, CsgRole::Paint, 1, huge, {0, 0, 0}, kBlue);
        addTool(rig, CsgRole::Subtract, 1, rig.column, {0, 0, 0});
        const Image img = render(rig);
        COMPARE_COLOR(at(img, 0), 'x');   // the hole stays a hole
        COMPARE_COLOR(at(img, 15), 'b');
    }
    void paintDoesNotColourCutFaces()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        const MeshHandle huge = rig.lib->add(primitives::makeBox({80, 80, 80})).value();
        addTool(rig, CsgRole::Paint, 1, huge, {0, 0, 0}, kBlue);
        addTool(rig, CsgRole::Subtract, 1, rig.box20, {0, 0, 20});
        const Image img = render(rig);
        COMPARE_COLOR(at(img, 0), 'r');   // cut face: base colour (paint is for surviving base surfaces)
        COMPARE_COLOR(at(img, 15), 'b');
    }
    void paintInsideShowsTheInteriorOfTheTool()
    {
        double blueWith = 0, blueWithout = 0;
        for (const bool inside : {false, true}) {
            Rig rig;
            VERIFY_RIG(rig);
            addBase(rig, 1, rig.box40, {}, kRed, 0.5f, CsgSurfaceMode::Front);
            addTool(rig, CsgRole::Paint, 1, rig.box10, {0, 0, 0}, kBlue, inside);
            (inside ? blueWith : blueWithout) = at(render(rig), 0).blueF();
        }
        QVERIFY2(blueWith > blueWithout + 0.03, qPrintable(QString("%1 vs %2").arg(blueWith).arg(blueWithout)));
    }

    // ---- opacity and surface modes ------------------------------------------------------------
    void surfaceModesSelectTheirSurfaces()
    {
        auto centerRed = [&](CsgSurfaceMode mode, int layers, float opacity) {
            Rig rig;
            if (!setupRig(rig, 1, 16, layers))
                return -1.0;
            addBase(rig, 1, rig.box40, {}, kRed, opacity, mode);
            addTool(rig, CsgRole::Subtract, 1, rig.box10, {0, 0, 0});   // 4 surfaces along the centre ray
            return at(render(rig), 0).redF() + 0.0;
        };
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        const double front = centerRed(CsgSurfaceMode::Front, 4, 0.4f);
        const double frontBack = centerRed(CsgSurfaceMode::FrontAndBack, 4, 0.4f);
        const double all4 = centerRed(CsgSurfaceMode::All, 4, 0.4f);
        const double all2 = centerRed(CsgSurfaceMode::All, 2, 0.4f);
        const double all1 = centerRed(CsgSurfaceMode::All, 1, 0.4f);
        QVERIFY(front >= 0);
        QVERIFY2(front < frontBack - 0.02, "front and back shows more than front");
        QVERIFY2(frontBack < all4 - 0.02, "ALL with 4 layers shows more than front and back");
        QVERIFY2(std::abs(all2 - frontBack) < 0.02, "ALL with 2 layers = nearest two");
        QVERIFY2(std::abs(all1 - front) < 0.01, "ALL with 1 layer = front");
    }
    void opaqueBaseShowsOnlyItsNearestSurface()
    {
        double values[3];
        int i = 0;
        for (auto mode : {CsgSurfaceMode::Front, CsgSurfaceMode::FrontAndBack, CsgSurfaceMode::All}) {
            Rig rig;
            VERIFY_RIG(rig);
            addBase(rig, 1, rig.box40, {}, kRed, 1.0f, mode);
            addTool(rig, CsgRole::Subtract, 1, rig.box10, {0, 0, 0}, kGreen, true);
            values[i++] = at(render(rig), 0).redF();
        }
        QVERIFY(std::abs(values[0] - values[1]) < 0.01);
        QVERIFY(std::abs(values[0] - values[2]) < 0.01);
    }
    void invisibleOrTransparentBasesAreHidden()
    {
        Rig rig;
        VERIFY_RIG(rig);
        const Entity b = addBase(rig, 1, rig.box40);
        rig.scene.setVisible(b, false);
        COMPARE_COLOR(at(render(rig), 0), 'x');
        rig.scene.setVisible(b, true);
        COMPARE_COLOR(at(render(rig), 0), 'r');
        rig.scene.patchComponent<MaterialComponent>(b, [](MaterialComponent& m) { m.opacity = 0.0f; });
        COMPARE_COLOR(at(render(rig), 0), 'x');
    }

    // ---- several bases, overlap and occlusion ------------------------------------------------
    void basesAreDepthOrderedTogether()
    {
        for (const double bz : {-30.0, 30.0}) {
            Rig rig;
            VERIFY_RIG(rig);
            addBase(rig, 1, rig.box40, {0, 0, 0}, kRed);
            addBase(rig, 2, rig.box40, {25, 0, bz}, kGreen);
            const Image img = render(rig);
            COMPARE_COLOR(at(img, -10), 'r');
            COMPARE_COLOR(at(img, 40), 'g');
            COMPARE_COLOR(at(img, 10), bz > 0 ? 'g' : 'r');   // overlap: the nearer base wins, whatever its index
        }
    }
    void translucentBaseBlendsOverAnOpaqueOneBehindIt()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40, {0, 0, 30}, kRed, 0.5f);
        addBase(rig, 2, rig.box40, {0, 0, -30}, kGreen);
        const test::Color c = at(render(rig), 0);
        QVERIFY2(c.redF() > 0.5 && c.greenF() > 0.5, qPrintable(QString("%1 %2 %3").arg(c.red()).arg(c.green()).arg(c.blue())));
    }
    void opaqueCsgSurfaceHidesLayersBehindIt()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40, {0, 0, 40}, kGreen);                                    // opaque, in front
        addBase(rig, 2, rig.box40, {0, 0, -30}, kRed, 0.5f, CsgSurfaceMode::All);          // translucent behind
        COMPARE_COLOR(at(render(rig), 0), 'g');
    }
    void ordinaryMeshesOcclude()
    {
        for (const double z : {80.0, -80.0}) {
            Rig rig;
            VERIFY_RIG(rig);
            addBase(rig, 1, rig.box40);
            const Entity e = rig.scene.createEntity("plain");
            rig.scene.addComponent<MeshComponent>(e, MeshComponent{rig.box20});
            MaterialComponent m;
            m.baseColor = {0.1f, 0.1f, 0.9f, 1};
            rig.scene.addComponent<MaterialComponent>(e, m);
            rig.scene.setLocalTransform(e, Transform::fromTranslation({0, 0, z}));
            const Image img = render(rig);
            COMPARE_COLOR(at(img, 0), z > 0 ? 'b' : 'r');
            COMPARE_COLOR(at(img, 15), 'r');
        }
    }

    // ---- storage limits ---------------------------------------------------------------------
    void fragmentOverflowIsReported()
    {
        Rig rig;
        VERIFY_RIG(rig, 1, 1);   // one fragment per pixel: the second crossing does not fit
        addBase(rig, 1, rig.box40);
        QCOMPARE(rig.csgRenderer->overflow().droppedFragments, std::uint64_t{0});
        (void)render(rig);
        QCOMPARE(rig.csgRenderer->capacity().fragmentsPerPixel, 1);
        QVERIFY(rig.csgRenderer->overflow().droppedFragments > 0);
        QVERIFY(rig.csgRenderer->overflow().overflowPixels > 0);
    }
    void noOverflowWithinCapacity()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        addTool(rig, CsgRole::Subtract, 1, rig.box10, {0, 0, 0});
        (void)render(rig);
        (void)render(rig);
        const auto o = rig.csgRenderer->overflow();
        QCOMPARE(o.droppedFragments, std::uint64_t{0});
        QCOMPARE(o.truncatedPixels, std::uint64_t{0});
    }
    void moreThanTwelveResultSurfacesAreTruncated()
    {
        Rig rig;
        VERIFY_RIG(rig, 1, 16, 32);
        const MeshHandle slab = rig.lib->add(primitives::makeBox({20, 20, 5})).value();
        for (std::uint32_t i = 0; i < 8; ++i)
            addBase(rig, i + 1, slab, {0, 0, -70.0 + 20.0 * i}, kRed, 0.3f, CsgSurfaceMode::FrontAndBack);   // 16 surfaces
        const Image img = render(rig);
        QCOMPARE(rig.csgRenderer->capacity().maxLayers, csg::kMaxResultSurfaces);
        QVERIFY(rig.csgRenderer->overflow().truncatedPixels > 0);
        QVERIFY(!isBackground(at(img, 0)));   // the nearest 12 still render
    }
    void tooManyOperandsAreDropped()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        for (int i = 0; i < 20; ++i)
            addTool(rig, CsgRole::Subtract, 1, rig.plate, {0, 0, 0});   // 15 allowed; the scene update goes on
        COMPARE_COLOR(at(render(rig), 0), 'x');
        const auto snap = rig.engine->extract(rig.scene);
        QCOMPARE(snap->items<CsgSnapshot>().front().bases[0].tools.size(), std::size_t(csg::kMaxToolsPerBase));
        QCOMPARE(snap->diagnostics.size(), std::size_t{5});
    }

    // ---- interactivity and resources ---------------------------------------------------------
    void movingToolsParentsAndCameraNeverRemesh()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        const Entity holder = addBase(rig, 9, rig.box10, {0, 0, 0}, kRed);
        rig.scene.setVisible(holder, false);   // an invisible anchor: placement only
        CsgComponent t;
        t.role = CsgRole::Subtract;
        t.targetId = 1;
        t.parentId = 9;
        const Entity tool = addOp(rig, {t, rig.plate, {0, 0, 0}, kGreen, 1.0f});

        COMPARE_COLOR(at(render(rig), 0), 'x');
        COMPARE_COLOR(at(render(rig), 12), 'r');
        const auto uploads = rig.engine->gpuMeshes().uploadCount();

        rig.scene.setLocalTransform(tool, Transform::fromTranslation({0, 12, 0}));        // the tool itself
        Image img = render(rig);
        COMPARE_COLOR(at(img, 0, 12), 'x');
        COMPARE_COLOR(at(img, 0, 0), 'r');

        rig.scene.setLocalTransform(holder, Transform::fromTranslation({12, 0, 0}));      // its parent
        img = render(rig);
        COMPARE_COLOR(at(img, 12, 12), 'x');
        COMPARE_COLOR(at(img, 0, 12), 'r');

        rig.scene.setLocalTransform(rig.camera, Transform::fromTranslation({20, 0, 300})); // the camera
        img = render(rig);
        COMPARE_COLOR(at(img, 32, 12), 'x');
        QCOMPARE(rig.engine->gpuMeshes().uploadCount(), uploads);   // nothing was remeshed or re-uploaded
    }
    void gpuResourcesAreReleasedAndRestored()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        addTool(rig, CsgRole::Subtract, 1, rig.plate, {0, 0, 0});
        COMPARE_COLOR(at(render(rig), 0), 'x');
        const auto tracked = rig.engine->graphics().trackedGpuBytes();
        QVERIFY(rig.csgRenderer->storageBytes() > 0);
        rig.engine->releaseGpuResources();
        QCOMPARE(rig.csgRenderer->storageBytes(), std::uint64_t{0});
        QVERIFY(rig.engine->graphics().trackedGpuBytes() < tracked);
        rig.engine->restoreGpuResources();
        const Image img = render(rig);
        COMPARE_COLOR(at(img, 0), 'x');
        COMPARE_COLOR(at(img, 15), 'r');
        QVERIFY(rig.csgRenderer->storageBytes() > 0);
    }
    void resizingTheTargetReallocatesTheStorage()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        (void)render(rig);
        const auto small = rig.csgRenderer->storageBytes();
        auto t = OffscreenTarget::create(rig.engine->graphics(), Size(256, 256), rhi::Texture::RGBA8, 1);
        QVERIFY(t.ok());
        rig.target = std::move(t).value();
        Image img;
        QVERIFY(renderTo(rig, img).ok());
        QVERIFY(rig.csgRenderer->storageBytes() > small);
        QVERIFY(dominant(test::pixelColor(img, 128, 128)) == 'r');
    }
    void multisampledTargetsWork()
    {
        Rig rig;
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        if (!setupRig(rig, 4))
            QSKIP("4x MSAA is not available");
        addBase(rig, 1, rig.box40);
        addTool(rig, CsgRole::Subtract, 1, rig.plate, {10, 0, 0});
        const Image img = render(rig);
        COMPARE_COLOR(at(img, 10), 'x');
        COMPARE_COLOR(at(img, -10), 'r');
    }
    void meshesWithoutNormalsAreAccepted()
    {
        Rig rig;
        VERIFY_RIG(rig);
        TriangleMesh soup;
        const TriangleMesh src = primitives::makeBox({40, 40, 40});
        for (std::uint32_t i : src.indices) {
            soup.positions.push_back(src.positions[i]);
            soup.indices.push_back(static_cast<std::uint32_t>(soup.positions.size() - 1));
        }
        addBase(rig, 1, rig.lib->add(std::move(soup)).value());
        COMPARE_COLOR(at(render(rig), 0), 'r');
    }
    void invalidOperandsAreDroppedAndRenderingContinues()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        TriangleMesh open = primitives::makeBox({10, 10, 10});
        open.indices.resize(open.indices.size() - 3);
        addTool(rig, CsgRole::Subtract, 1, rig.lib->add(open).value(), {0, 0, 0});
        COMPARE_COLOR(at(render(rig), 0), 'r');   // the leaky tool is ignored
        QCOMPARE(rig.engine->extract(rig.scene)->diagnostics.size(), std::size_t{1});
    }
};

QTEST_GUILESS_MAIN(TstGpuCsg)
#include "tst_render.moc"
