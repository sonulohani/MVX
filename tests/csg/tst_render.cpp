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

#include <mvx/csg/CsgPicking.hpp>
#include <mvx/csg/CsgRenderer.hpp>
#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/rendering/MeshRenderer.hpp>

using namespace mvx;

namespace {

constexpr Vec4f kRed{0.9f, 0.1f, 0.1f, 1}, kGreen{0.1f, 0.9f, 0.1f, 1}, kBlue{0.1f, 0.1f, 0.9f, 1};

TransparencyMode gTransparency = TransparencyMode::Sorted;   // the mode setupRig() configures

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
    cfg.rendering.transparency = gTransparency;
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


/// Pick at a world (x, y) position of the z-facing view (same mapping as `at`).
Result<std::optional<PickHit>> pickAt(Rig& rig, double xMm, double yMm = 0.0, std::uint32_t layerMask = 0xFFFFFFFFu)
{
    PickOptions o;
    o.viewport = Size(static_cast<int>(rig.target->size().width()), static_cast<int>(rig.target->size().height()));
    o.pixel = Point(static_cast<int>(64 + 0.8 * xMm), static_cast<int>(64 - 0.8 * yMm));
    o.layerMask = layerMask;
    return rig.engine->pickPoint(rig.engine->extract(rig.scene), rig.camera, o);
}

/// World position of the centre of the pixel `at` samples.
double pixelCentreX(double xMm) { return (static_cast<int>(64 + 0.8 * xMm) + 0.5 - 64) / 0.8; }
double pixelCentreY(double yMm) { return (64 - static_cast<int>(64 - 0.8 * yMm) - 0.5) / 0.8; }

#define VERIFY_HIT(result)                                                                      \
    QVERIFY2((result).ok(), (result).ok() ? "" : (result).error().message.c_str());            \
    QVERIFY((result).value().has_value())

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

    // ---- picking ----------------------------------------------------------------------------
    void pickReturnsTheBaseWhereItIsVisible()
    {
        Rig rig;
        VERIFY_RIG(rig);
        const Entity base = addBase(rig, 1, rig.box40);
        auto r = pickAt(rig, 15, 15);
        VERIFY_HIT(r);
        const PickHit& h = *r.value();
        QCOMPARE(h.entity, base);
        QCOMPARE(h.surface, PickSurface::CsgBase);
        QVERIFY(h.tool.isNull());
        QVERIFY(h.hasNormal);
        QVERIFY(std::abs(h.position.z - 20.0) < 1e-2);
        QVERIFY(std::abs(h.position.x - pixelCentreX(15)) < 1e-2);
        QVERIFY(std::abs(h.position.y - pixelCentreY(15)) < 1e-2);
        QVERIFY(std::abs(h.normal.z - 1.0) < 1e-3);
        auto e = rig.engine->pick(rig.engine->extract(rig.scene), rig.camera, [&] {
            PickOptions o;
            o.viewport = Size(128, 128);
            o.pixel = Point(76, 52);
            return o;
        }());
        QVERIFY(e.ok() && e.value() && *e.value() == base);
        MVX_VERIFY_NO_VALIDATION_MESSAGES(&rig.engine->graphics());
    }
    void pickOnACutFaceReturnsTheBaseTheToolAndTheExactCutPlane()
    {
        Rig rig;
        VERIFY_RIG(rig);
        const Entity base = addBase(rig, 1, rig.box40);
        const Entity tool = addTool(rig, CsgRole::Subtract, 1, rig.box10, {0, 0, 20});   // pocket: floor at z = 15
        auto r = pickAt(rig, 0, 0);
        VERIFY_HIT(r);
        const PickHit& h = *r.value();
        QCOMPARE(h.entity, base);
        QCOMPARE(h.surface, PickSurface::CsgCutFace);
        QCOMPARE(h.tool, tool);
        QVERIFY(std::abs(h.position.z - 15.0) < 1e-2);   // the cut face, not the base surface at z = 20
        QVERIFY(std::abs(h.normal.z - 1.0) < 1e-3 && std::abs(h.normal.x) < 1e-3 && std::abs(h.normal.y) < 1e-3);
        // the side wall of the pocket: tool face x = +5 seen edge-on is not hit by an orthographic ray; beside the pocket
        // the base surface is back
        r = pickAt(rig, 12, 0);
        VERIFY_HIT(r);
        QCOMPARE(r.value()->surface, PickSurface::CsgBase);
        QVERIFY(std::abs(r.value()->position.z - 20.0) < 1e-2);
        MVX_VERIFY_NO_VALIDATION_MESSAGES(&rig.engine->graphics());
    }
    void pickOnACurvedCutFaceFollowsTheResultSurface()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        const Entity tool = addTool(rig, CsgRole::Subtract, 1, rig.sphere12, {0, 0, 20});
        auto r = pickAt(rig, 6, 0);   // inside the sphere's footprint, off-centre
        VERIFY_HIT(r);
        const PickHit& h = *r.value();
        QCOMPARE(h.surface, PickSurface::CsgCutFace);
        QCOMPARE(h.tool, tool);
        const double x = h.position.x, y = h.position.y;
        // on the sphere (centre (0,0,20), radius 12), lower half; the UV sphere is a tessellation: allow its sag
        const double dist = std::sqrt(x * x + y * y + (h.position.z - 20.0) * (h.position.z - 20.0));
        QVERIFY2(std::abs(dist - 12.0) < 0.2, qPrintable(QString::number(dist)));
        QVERIFY(h.position.z < 20.0);
        QVERIFY(h.normal.z > 0.5);                       // faces the cavity (towards the viewer)
    }
    void pickCarvedThroughToTheFarWall()
    {
        Rig rig;
        VERIFY_RIG(rig);
        const Entity front = addBase(rig, 1, rig.box40, {0, 0, 0});
        const Entity back = addBase(rig, 2, rig.box40, {0, 0, -50}, kBlue);   // front face at z = -30
        addTool(rig, CsgRole::Subtract, 1, rig.plate, {0, 0, 0});              // hole through the front base only
        auto r = pickAt(rig, 0, 0);
        VERIFY_HIT(r);
        QCOMPARE(r.value()->entity, back);
        QCOMPARE(r.value()->surface, PickSurface::CsgBase);
        QVERIFY(std::abs(r.value()->position.z + 30.0) < 1e-2);
        r = pickAt(rig, 15, 0);
        VERIFY_HIT(r);
        QCOMPARE(r.value()->entity, front);
        QVERIFY(std::abs(r.value()->position.z - 20.0) < 1e-2);
    }
    void pickThroughAHoleToTheBackgroundIsEmpty()
    {
        Rig rig;
        VERIFY_RIG(rig);
        addBase(rig, 1, rig.box40);
        addTool(rig, CsgRole::Subtract, 1, rig.plate, {0, 0, 0});
        auto r = pickAt(rig, 0, 0);
        QVERIFY(r.ok());
        QVERIFY(!r.value().has_value());
        r = pickAt(rig, 55, 55);   // plain background
        QVERIFY(r.ok());
        QVERIFY(!r.value().has_value());
        MVX_VERIFY_NO_VALIDATION_MESSAGES(&rig.engine->graphics());
    }
    void pickIgnoresInvisibleToolsAndRespectsLayerMasks()
    {
        Rig rig;
        VERIFY_RIG(rig);
        const Entity base = addBase(rig, 1, rig.box40);
        const Entity tool = addTool(rig, CsgRole::Subtract, 1, rig.box10, {0, 0, 20});
        rig.scene.setVisible(tool, false);
        auto r = pickAt(rig, 0, 0);
        VERIFY_HIT(r);
        QCOMPARE(r.value()->surface, PickSurface::CsgBase);
        QVERIFY(std::abs(r.value()->position.z - 20.0) < 1e-2);
        rig.scene.setVisible(tool, true);
        r = pickAt(rig, 0, 0);
        VERIFY_HIT(r);
        QCOMPARE(r.value()->surface, PickSurface::CsgCutFace);

        rig.scene.addComponent<RenderLayerComponent>(base, RenderLayerComponent{2u});
        r = pickAt(rig, 0, 0, 1u);   // the base is on layer 2 only
        QVERIFY(r.ok() && !r.value().has_value());
        r = pickAt(rig, 15, 15, 2u);
        VERIFY_HIT(r);
        QCOMPARE(r.value()->entity, base);
    }
    void pickPaintedSurfaceNamesThePaintTool()
    {
        Rig rig;
        VERIFY_RIG(rig);
        const Entity base = addBase(rig, 1, rig.box40);
        const Entity paint = addTool(rig, CsgRole::Paint, 1, rig.sphere12, {0, 0, 20});
        auto r = pickAt(rig, 0, 0);
        VERIFY_HIT(r);
        QCOMPARE(r.value()->entity, base);
        QCOMPARE(r.value()->surface, PickSurface::CsgBase);
        QCOMPARE(r.value()->tool, paint);
        QVERIFY(std::abs(r.value()->position.z - 20.0) < 1e-2);
        r = pickAt(rig, 25, 25);   // outside the paint (and the base)
        QVERIFY(r.ok() && !r.value().has_value());
        r = pickAt(rig, 18, 0);    // base surface outside the tool
        VERIFY_HIT(r);
        QVERIFY(r.value()->tool.isNull());
    }
    void nearestOfOrdinaryMeshAndCsgResultWins()
    {
        for (const double z : {80.0, -80.0}) {
            Rig rig;
            VERIFY_RIG(rig);
            const Entity base = addBase(rig, 1, rig.box40);
            const Entity plain = rig.scene.createEntity("plain");
            rig.scene.addComponent<MeshComponent>(plain, MeshComponent{rig.box20});
            rig.scene.setLocalTransform(plain, Transform::fromTranslation({0, 0, z}));
            auto r = pickAt(rig, 0, 0);
            VERIFY_HIT(r);
            if (z > 0) {
                QCOMPARE(r.value()->entity, plain);
                QCOMPARE(r.value()->surface, PickSurface::Mesh);
                QVERIFY(r.value()->hasNormal);
                QVERIFY(std::abs(r.value()->normal.z - 1.0) < 1e-3);
                QVERIFY(std::abs(r.value()->position.z - (z + 10.0)) < 1e-2);
            } else {
                QCOMPARE(r.value()->entity, base);
                QCOMPARE(r.value()->surface, PickSurface::CsgBase);
                QVERIFY(std::abs(r.value()->position.z - 20.0) < 1e-2);
            }
            r = pickAt(rig, 15, 15);   // the ordinary mesh does not cover this pixel
            VERIFY_HIT(r);
            QCOMPARE(r.value()->entity, base);
            MVX_VERIFY_NO_VALIDATION_MESSAGES(&rig.engine->graphics());
        }
    }
    void pickWorksWithMultisampling()
    {
        Rig rig;
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        if (!setupRig(rig, 4))
            QSKIP("4x MSAA is not available");
        const Entity base = addBase(rig, 1, rig.box40);
        const Entity tool = addTool(rig, CsgRole::Subtract, 1, rig.box10, {0, 0, 20});
        (void)render(rig);   // pick after a multisampled frame
        auto r = pickAt(rig, 0, 0);
        VERIFY_HIT(r);
        QCOMPARE(r.value()->entity, base);
        QCOMPARE(r.value()->tool, tool);
        QVERIFY(std::abs(r.value()->position.z - 15.0) < 1e-2);
        MVX_VERIFY_NO_VALIDATION_MESSAGES(&rig.engine->graphics());
    }
    void pickTranslucentStacksReportTheNearestResultSurface()
    {
        Rig rig;
        VERIFY_RIG(rig);
        const Entity base = addBase(rig, 1, rig.box40, {}, kRed, 0.5f, CsgSurfaceMode::All);
        auto r = pickAt(rig, 10, 10);
        VERIFY_HIT(r);
        QCOMPARE(r.value()->entity, base);
        QVERIFY(std::abs(r.value()->position.z - 20.0) < 1e-2);
    }
    void surfaceCoordinatesConvertToMeshSpace()
    {
        Rig rig;
        VERIFY_RIG(rig);
        const Entity base = addBase(rig, 1, rig.box40, {30, -10, 0});
        const Entity tool = addTool(rig, CsgRole::Subtract, 1, rig.box10, {30, -10, 20});
        auto snapshot = rig.engine->extract(rig.scene);
        auto r = pickAt(rig, 40, -5);   // base surface, +10 and +5 from the base centre
        VERIFY_HIT(r);
        auto c = csgSurfaceCoordinates(*r.value(), *snapshot, rig.lib.get());
        QVERIFY(c.has_value());
        QVERIFY(std::abs(c->localPosition.x - (r.value()->position.x - 30.0)) < 1e-9);
        QVERIFY(std::abs(c->localPosition.z - 20.0) < 1e-2);
        QVERIFY(c->hasMesh);
        QVERIFY(c->triangleDistance < 1e-2);
        QVERIFY(std::abs(c->triangleNormal.z - 1.0) < 1e-6);
        QVERIFY(std::abs(c->barycentric.x + c->barycentric.y + c->barycentric.z - 1.0) < 1e-9);
        // the vertex is a corner of the face z = 20 (x, y = +-20)
        QVERIFY(std::abs(std::abs(c->nearestVertexPosition.x) - 20.0) < 1e-6);
        QVERIFY(std::abs(c->nearestVertexPosition.z - 20.0) < 1e-6);

        r = pickAt(rig, 30, -10);   // on the pocket floor: 5 mm below the base surface
        VERIFY_HIT(r);
        QCOMPARE(r.value()->tool, tool);
        c = csgSurfaceCoordinates(*r.value(), *snapshot, rig.lib.get());
        QVERIFY(c && c->hasMesh);
        QVERIFY(std::abs(c->localPosition.z - 15.0) < 1e-2);
        QVERIFY(std::abs(c->triangleDistance - 5.0) < 0.05);
        // without mesh data only the local position is available
        c = csgSurfaceCoordinates(*r.value(), *snapshot, nullptr);
        QVERIFY(c && !c->hasMesh);
        PickHit unknown = *r.value();
        unknown.entity = Entity{12345, 1};
        QVERIFY(!csgSurfaceCoordinates(unknown, *snapshot, rig.lib.get()).has_value());
        (void)base;
    }
    void surfaceCoordinatesOfOrdinaryMeshes()
    {
        Rig rig;
        VERIFY_RIG(rig);
        const Entity plain = rig.scene.createEntity("plain");
        rig.scene.addComponent<MeshComponent>(plain, MeshComponent{rig.box20});
        rig.scene.setLocalTransform(plain, Transform::fromTranslation({10, 0, 0}));
        auto snapshot = rig.engine->extract(rig.scene);
        auto r = pickAt(rig, 12, 3);
        VERIFY_HIT(r);
        QCOMPARE(r.value()->entity, plain);
        auto c = pickSurfaceCoordinates(*r.value(), *snapshot, rig.lib.get());
        QVERIFY(c && c->hasMesh);
        QVERIFY(std::abs(c->localPosition.x - (r.value()->position.x - 10.0)) < 1e-9);
        QVERIFY(std::abs(c->localPosition.z - 10.0) < 1e-2);
        QVERIFY(c->triangleDistance < 1e-2);
        QVERIFY(std::abs(c->triangleNormal.z - 1.0) < 1e-6);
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

    // ---- unified transparency: CSG results interleave with ordinary translucent meshes ----------------------------------
    void translucentCsgInterleavesWithTranslucentMeshes_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("sorted") << static_cast<int>(TransparencyMode::Sorted);
        QTest::newRow("weighted blended") << static_cast<int>(TransparencyMode::WeightedBlended);
        QTest::newRow("depth peeling") << static_cast<int>(TransparencyMode::DepthPeeling);
        QTest::newRow("a-buffer") << static_cast<int>(TransparencyMode::ABuffer);
    }
    void translucentCsgInterleavesWithTranslucentMeshes()
    {
        QFETCH(int, mode);
        const auto transparency = static_cast<TransparencyMode>(mode);
        const bool approximate = transparency == TransparencyMode::WeightedBlended;
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();

        const Vec4f kDim{0.5f, 0.1f, 0.1f, 1};
        // the lit colour of the red CSG face (headlight: the same for every face towards the camera)
        gTransparency = TransparencyMode::Sorted;
        test::Color lit;
        {
            Rig rig;
            QVERIFY(setupRig(rig));
            addBase(rig, 1, rig.box40, {0, 0, 0}, kDim, 1.0f);   // dim enough that lighting does not clamp
            lit = at(render(rig), 0);
        }
        const auto rgb = [](const test::Color& c) { return std::array<double, 3>{c.redF(), c.greenF(), c.blueF()}; };
        const std::array<double, 3> csgColour = rgb(lit), bg{20 / 255.0, 23 / 255.0, 28 / 255.0}, green{0.1, 0.9, 0.1};
        // front-to-back over: layers are {alpha, colour}
        const auto over = [&](std::initializer_list<std::pair<double, std::array<double, 3>>> layers) {
            std::array<double, 3> out{0, 0, 0};
            double t = 1.0;
            for (const auto& [a, c] : layers) {
                for (int i = 0; i < 3; ++i)
                    out[static_cast<std::size_t>(i)] += t * a * c[static_cast<std::size_t>(i)];
                t *= 1.0 - a;
            }
            for (int i = 0; i < 3; ++i)
                out[static_cast<std::size_t>(i)] += t * bg[static_cast<std::size_t>(i)];
            return out;
        };
        const auto apart = [&](const test::Color& c, const std::array<double, 3>& e) {
            return std::max({std::abs(c.red() - std::lround(e[0] * 255)), std::abs(c.green() - std::lround(e[1] * 255)),
                             std::abs(c.blue() - std::lround(e[2] * 255))});
        };
        const auto text = [&](const test::Color& c, const std::array<double, 3>& e) {
            return QString("got (%1,%2,%3) expected (%4,%5,%6)").arg(c.red()).arg(c.green()).arg(c.blue())
                .arg(std::lround(e[0] * 255)).arg(std::lround(e[1] * 255)).arg(std::lround(e[2] * 255));
        };
        const std::pair<double, std::array<double, 3>> csg{0.5, csgColour}, plate{0.5, green};

        struct Case {
            const char* name;
            double plateZ;
            CsgSurfaceMode surfaces;
            std::vector<std::array<double, 3>> acceptable;   // any of these is a correct answer for the mode
        };
        const std::vector<Case> cases = {
            {"plate in front of the CSG base", 60.0, CsgSurfaceMode::Front, {over({plate, csg})}},
            {"plate behind the CSG base", -60.0, CsgSurfaceMode::Front, {over({csg, plate})}},
            // the plate lies between the front and the back surface of the base: exact in depth peeling and the
            // A-buffer; whole-object sorting (Sorted) draws the CSG result entirely over or entirely under it
            {"plate between the two CSG surfaces", 0.0, CsgSurfaceMode::FrontAndBack,
             transparency == TransparencyMode::DepthPeeling || transparency == TransparencyMode::ABuffer
                 ? std::vector<std::array<double, 3>>{over({csg, plate, csg})}
                 : std::vector<std::array<double, 3>>{over({csg, csg, plate}), over({plate, csg, csg})}},
        };
        for (const Case& c : cases) {
            gTransparency = transparency;
            Rig rig;
            QVERIFY(setupRig(rig));
            addBase(rig, 1, rig.box40, {0, 0, 0}, kDim, 0.5f, c.surfaces);
            const Entity e = rig.scene.createEntity("plate");
            rig.scene.addComponent<MeshComponent>(e, MeshComponent{rig.lib->add(primitives::makeBox({90, 90, 2})).value()});
            MaterialComponent m;
            m.shading = ShadingModel::Unlit;
            m.baseColor = kGreen;
            m.opacity = 0.5f;
            rig.scene.addComponent<MaterialComponent>(e, m);
            // the plate's front face is at z + 1; for z = 0 that is between the base's faces at +20 and -20
            rig.scene.setLocalTransform(e, Transform::fromTranslation({0, 0, c.plateZ}));
            const Image img = render(rig);
            const test::Color centre = at(img, 0);
            bool ok = false;
            for (const auto& expected : c.acceptable)
                ok = ok || apart(centre, expected) <= (approximate ? 70 : 5);
            QVERIFY2(ok, qPrintable(QString("%1: %2").arg(c.name, text(centre, c.acceptable.front()))));
            // beside the base only the plate is there
            QVERIFY2(apart(at(img, 35), over({plate})) <= (approximate ? 10 : 3), qPrintable(text(at(img, 35), over({plate}))));
            QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
            QCOMPARE((qulonglong)rig.csgRenderer->overflow().droppedFragments, (qulonglong)0);
        }
        gTransparency = TransparencyMode::Sorted;
    }

    void opaqueMeshesStillOccludeTranslucentCsgInEveryMode_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("sorted") << static_cast<int>(TransparencyMode::Sorted);
        QTest::newRow("weighted blended") << static_cast<int>(TransparencyMode::WeightedBlended);
        QTest::newRow("depth peeling") << static_cast<int>(TransparencyMode::DepthPeeling);
        QTest::newRow("a-buffer") << static_cast<int>(TransparencyMode::ABuffer);
    }
    void opaqueMeshesStillOccludeTranslucentCsgInEveryMode()
    {
        QFETCH(int, mode);
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        gTransparency = static_cast<TransparencyMode>(mode);
        Rig rig;
        QVERIFY(setupRig(rig));
        addBase(rig, 1, rig.box40, {0, 0, 0}, kRed, 0.5f);
        const Entity e = rig.scene.createEntity("wall");
        rig.scene.addComponent<MeshComponent>(e, MeshComponent{rig.box20});
        MaterialComponent m;
        m.baseColor = {0.1f, 0.1f, 0.9f, 1};
        rig.scene.addComponent<MaterialComponent>(e, m);
        rig.scene.setLocalTransform(e, Transform::fromTranslation({0, 0, 10}));   // front face at z = 20, level with the base's
        const Image img = render(rig);
        COMPARE_COLOR(at(img, 0), 'b');          // the opaque mesh in front hides the whole translucent base
        QVERIFY(dominant(at(img, 15)) != 'x');   // the base around it is still drawn
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
        gTransparency = TransparencyMode::Sorted;
    }
};

QTEST_GUILESS_MAIN(TstGpuCsg)
#include "tst_render.moc"
