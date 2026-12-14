// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Mesh/volume compositing on a real Vulkan device (skipped without one): opaque geometry occludes the ray-marched
// samples behind it, translucent meshes interleave with the volume in every transparency mode, the camera may be
// inside the volume, slice (MPR) mode and MSAA follow the same rules. Expected colours are computed analytically from
// a uniform volume (alpha is exact for it: opacity is "per reference step", so a ray of length L accumulates
// 1 - (1 - a0)^(L / 2 mm)), see docs/unified_transparency.md.
//
// The camera is orthographic (160 mm tall, 128 px => 0.8 px/mm) looking down -Z from z = 300 unless a test moves it.
// The volume is 32^3 voxels of 2 mm centred on the origin: the box spans -32..32 mm in every axis.

#include <QtTest>

#include <GpuTestSupport.hpp>

#include <cmath>
#include <vector>

#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/imaging/Phantom.hpp>
#include <mvx/rendering/MeshRenderer.hpp>
#include <mvx/rendering/Passes.hpp>
#include <mvx/volume/VolumeRenderer.hpp>

using namespace mvx;

namespace {

struct Rgb {
    double r = 0, g = 0, b = 0;
};
constexpr Rgb kBackground{20.0 / 255, 23.0 / 255, 28.0 / 255};   // 0.08, 0.09, 0.11 as 8-bit
constexpr Rgb kVolumeColour{1, 0, 0};
constexpr double kVolumeAlpha = 5.0 / 255.0;                     // per 2 mm (exactly representable in the 8-bit LUT)
constexpr Vec4f kBoxColour{0.1f, 0.2f, 0.9f, 1.0f};
constexpr Rgb kBox{0.1, 0.2, 0.9};
constexpr Rgb kSlab{0.1, 0.9, 0.1};

struct Segment {
    double alpha;
    Rgb colour;
};

/// Front-to-back "over" of the segments on the background.
Rgb composite(const std::vector<Segment>& frontToBack, Rgb background = kBackground)
{
    Rgb out;
    double transmittance = 1.0;
    for (const Segment& s : frontToBack) {
        out.r += transmittance * s.alpha * s.colour.r;
        out.g += transmittance * s.alpha * s.colour.g;
        out.b += transmittance * s.alpha * s.colour.b;
        transmittance *= 1.0 - s.alpha;
    }
    out.r += transmittance * background.r;
    out.g += transmittance * background.g;
    out.b += transmittance * background.b;
    return out;
}

Segment volume(double lengthMm) { return {1.0 - std::pow(1.0 - kVolumeAlpha, lengthMm / 2.0), kVolumeColour}; }
Segment opaque(Rgb c) { return {1.0, c}; }
Segment translucent(double alpha, Rgb c) { return {alpha, c}; }

struct Rig {
    std::shared_ptr<VolumeLibrary> library = std::make_shared<VolumeLibrary>();
    std::unique_ptr<Engine> engine;
    std::unique_ptr<OffscreenTarget> target;
    Scene scene;
    Entity camera, volumeEntity;
    MeshHandle box;
    int size = 128;
};

bool setupRig(Rig& rig, TransparencyMode mode, int samples = 1, bool allModesGraph = false, int aBufferNodes = 8)
{
    EngineConfig cfg;
    cfg.graphics = test::testGraphicsConfig();
    cfg.rendering.transparency = mode;
    cfg.rendering.depthPeelLayers = 4;
    cfg.rendering.aBufferNodesPerPixel = aBufferNodes;
    EngineBuilder builder;
    builder.setConfig(cfg).setLogger(test::testLog().logger());
    builder.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor());
    builder.addRenderer<MeshRenderer>();
    builder.addRenderer(std::make_unique<VolumeRenderer>(rig.library));
    if (allModesGraph) {   // the translucent passes of every mode: Engine::setTransparency can switch between them
        RenderGraph g;
        g.addPass<OpaquePass>(g.viewColor(), g.viewDepth());
        addTranslucentPassesForAllModes(g);
        builder.setRenderGraph(std::move(g));
    }
    auto e = builder.build();
    if (!e) {
        qWarning() << QString::fromStdString(e.error().message);
        return false;
    }
    rig.engine = std::move(e).value();
    auto t = OffscreenTarget::create(rig.engine->graphics(), Size(rig.size, rig.size), rhi::Texture::RGBA8, samples);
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

    auto vol = makeSpherePhantom({32, 32, 32}, {2, 2, 2}, 1.0e6, 40, 40);   // uniform 40 HU
    if (!vol)
        return false;
    auto h = rig.library->add(vol.value());
    if (!h)
        return false;
    rig.volumeEntity = rig.scene.createEntity("Volume");
    VolumeComponent vc;
    vc.volume = h.value();
    vc.mode = VolumeRenderMode::Dvr;
    vc.transferFunction = TransferFunction({{0.0, {1, 0, 0, static_cast<float>(kVolumeAlpha)}},
                                            {1.0, {1, 0, 0, static_cast<float>(kVolumeAlpha)}}});
    rig.scene.addComponent<VolumeComponent>(rig.volumeEntity, vc);
    return true;
}

Entity addBox(Rig& rig, Vec3 size, Vec3 centre, Vec4f colour, float opacity = 1.0f)
{
    auto mesh = rig.engine->meshLibrary()->add(primitives::makeBox(size));
    const Entity e = rig.scene.createEntity("box");
    rig.scene.addComponent<MeshComponent>(e, MeshComponent{mesh.value()});
    MaterialComponent m;
    m.shading = ShadingModel::Unlit;
    m.baseColor = colour;
    m.opacity = opacity;
    rig.scene.addComponent<MaterialComponent>(e, m);
    rig.scene.setLocalTransform(e, Transform::fromTranslation(centre));
    return e;
}

Image render(Rig& rig)
{
    Image out;
    RenderOptions opts;
    opts.readback = [&](Image img) { out = std::move(img); };
    auto stats = rig.engine->render(rig.scene, rig.camera, RenderTargetInfo::fromOffscreen(*rig.target), opts);
    if (!stats.ok())
        qWarning() << QString::fromStdString(stats.error().message);
    return out;
}

test::Color at(const Image& img, double xMm, double yMm = 0.0)
{
    return test::pixelColor(img, static_cast<int>(64 + 0.8 * xMm), static_cast<int>(64 - 0.8 * yMm));
}

/// Largest channel difference in 8-bit levels.
int levelsApart(const test::Color& c, Rgb e)
{
    return std::max({std::abs(c.red() - static_cast<int>(std::lround(e.r * 255))),
                     std::abs(c.green() - static_cast<int>(std::lround(e.g * 255))),
                     std::abs(c.blue() - static_cast<int>(std::lround(e.b * 255)))});
}

QString describe(const test::Color& c, Rgb e)
{
    return QStringLiteral("got (%1,%2,%3) expected (%4,%5,%6)")
        .arg(c.red()).arg(c.green()).arg(c.blue())
        .arg(std::lround(e.r * 255)).arg(std::lround(e.g * 255)).arg(std::lround(e.b * 255));
}

#define COMPARE_PIXEL(color, expected, tolerance) \
    QVERIFY2(levelsApart((color), (expected)) <= (tolerance), qPrintable(describe((color), (expected))))

/// Pixels that differ between two images.
std::vector<bool> changedPixels(const Image& a, const Image& b, int threshold = 2)
{
    std::vector<bool> out(static_cast<std::size_t>(a.width * a.height));
    for (int y = 0; y < a.height; ++y)
        for (int x = 0; x < a.width; ++x) {
            const auto pa = test::pixelColor(a, x, y), pb = test::pixelColor(b, x, y);
            out[static_cast<std::size_t>(y * a.width + x)] =
                std::max({std::abs(pa.red() - pb.red()), std::abs(pa.green() - pb.green()), std::abs(pa.blue() - pb.blue())}) > threshold;
        }
    return out;
}

/// The changed pixels cover a rectangle (x0..x1, y0..y1 in mm) exactly, up to one pixel of rasterisation slack.
bool changedExactly(const std::vector<bool>& changed, int width, int height, double x0, double x1, double y0, double y1)
{
    const int px0 = static_cast<int>(std::ceil(64 + 0.8 * x0)), px1 = static_cast<int>(std::floor(64 + 0.8 * x1));
    const int py0 = static_cast<int>(std::ceil(64 - 0.8 * y1)), py1 = static_cast<int>(std::floor(64 - 0.8 * y0));
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const bool c = changed[static_cast<std::size_t>(y * width + x)];
            const bool core = x > px0 && x < px1 - 1 && y > py0 && y < py1 - 1;           // strictly inside
            const bool slack = x >= px0 - 1 && x <= px1 + 1 && y >= py0 - 1 && y <= py1 + 1; // inside + 1 px
            if (core && !c)
                return false;
            if (!slack && c)
                return false;
        }
    return true;
}

const char* modeName(TransparencyMode m) { return toString(m); }

} // namespace

Q_DECLARE_METATYPE(mvx::TransparencyMode)

class TstVolumeComposite : public QObject {
    Q_OBJECT

    static void modes()
    {
        QTest::addColumn<TransparencyMode>("mode");
        QTest::newRow("sorted") << TransparencyMode::Sorted;
        QTest::newRow("weighted blended") << TransparencyMode::WeightedBlended;
        QTest::newRow("depth peeling") << TransparencyMode::DepthPeeling;
        QTest::newRow("a-buffer") << TransparencyMode::ABuffer;
    }

    /// The modes that order translucent meshes and volume pieces exactly per pixel.
    static void exactModes()
    {
        QTest::addColumn<TransparencyMode>("mode");
        QTest::newRow("depth peeling") << TransparencyMode::DepthPeeling;
        QTest::newRow("a-buffer") << TransparencyMode::ABuffer;
    }

private slots:
    void initTestCase() { qRegisterMetaType<TransparencyMode>(); }

    void volumeAloneMatchesTheAnalyticModel()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig, TransparencyMode::Sorted));
        const Image img = render(rig);
        COMPARE_PIXEL(at(img, 0), composite({volume(64)}), 2);
        COMPARE_PIXEL(at(img, 20, 15), composite({volume(64)}), 2);
        COMPARE_PIXEL(at(img, 45), kBackground, 1);                    // outside the box
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    // ---- (a) opaque geometry occludes the samples behind it --------------------------------------------------------
    void opaqueBoxInFrontOfTheVolumeOccludesExactlyItsPixels_data() { modes(); }
    void opaqueBoxInFrontOfTheVolumeOccludesExactlyItsPixels()
    {
        QFETCH(TransparencyMode, mode);
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig, mode));
        const Image baseline = render(rig);
        addBox(rig, {20, 20, 20}, {0, 0, 60}, kBoxColour);             // entirely above the volume (z 50..70)
        const Image img = render(rig);
        COMPARE_PIXEL(at(img, 0), composite({opaque(kBox)}), 1);       // covered: the box, no volume at all
        COMPARE_PIXEL(at(img, 7, -7), composite({opaque(kBox)}), 1);
        COMPARE_PIXEL(at(img, -20, 10), composite({volume(64)}), 2);   // uncovered: the plain volume
        COMPARE_PIXEL(at(img, 20, 15), composite({volume(64)}), 2);
        QVERIFY2(changedExactly(changedPixels(img, baseline), img.width, img.height, -10, 10, -10, 10),
                 "the box must change exactly the pixels it covers");
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void opaqueBoxInsideTheVolumeStopsTheRay_data() { modes(); }
    void opaqueBoxInsideTheVolumeStopsTheRay()
    {
        QFETCH(TransparencyMode, mode);
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig, mode));
        const Image baseline = render(rig);
        // x 20..60, z -10..10: the part with x < 32 lies inside the volume box, the rest outside it
        addBox(rig, {40, 20, 20}, {40, 0, 0}, kBoxColour);
        const Image img = render(rig);
        COMPARE_PIXEL(at(img, 26), composite({volume(22), opaque(kBox)}), 3);   // z 32 -> 10 of volume, then the box
        COMPARE_PIXEL(at(img, 45), composite({opaque(kBox)}), 1);               // beside the volume: the box alone
        COMPARE_PIXEL(at(img, 0), composite({volume(64)}), 2);
        COMPARE_PIXEL(at(img, 26, 20), composite({volume(64)}), 2);             // above the box (|y| > 10)
        QVERIFY2(changedExactly(changedPixels(img, baseline), img.width, img.height, 20, 60, -10, 10),
                 "the box must change exactly the pixels it covers");
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void opaqueBoxBehindTheVolumeIsHiddenByIt_data() { modes(); }
    void opaqueBoxBehindTheVolumeIsHiddenByIt()
    {
        QFETCH(TransparencyMode, mode);
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig, mode));
        addBox(rig, {20, 20, 20}, {0, 0, -60}, kBoxColour);            // z -70..-50, below the volume
        const Image img = render(rig);
        COMPARE_PIXEL(at(img, 0), composite({volume(64), opaque(kBox)}), 2);   // full ray, then the box behind it
    }

    // ---- (b) a translucent mesh inside, in front of and behind the volume -----------------------------------------
    void switchingTheModeAtRuntimeMatchesAnEngineBuiltInThatMode_data() { modes(); }
    void switchingTheModeAtRuntimeMatchesAnEngineBuiltInThatMode()
    {
        QFETCH(TransparencyMode, mode);
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        auto populate = [](Rig& rig) {
            addBox(rig, {90, 90, 2}, {0, 0, 40}, {0.1f, 0.9f, 0.1f, 1.0f}, 0.5f);
            addBox(rig, {50, 50, 2}, {10, 5, -30}, {0.9f, 0.1f, 0.1f, 1.0f}, 0.4f);
        };
        Rig live, fresh;
        QVERIFY(setupRig(live, TransparencyMode::Sorted, 1, true));
        QVERIFY(setupRig(fresh, mode, 1, true));
        populate(live);
        populate(fresh);
        (void)render(live);   // a frame in the original mode first
        live.engine->setTransparency(mode, 4);
        QCOMPARE(live.engine->config().rendering.transparency, mode);
        const Image switched = render(live);
        const Image reference = render(fresh);
        QVERIFY(switched.width == 128 && reference.width == 128);
        const auto changed = changedPixels(switched, reference);
        QCOMPARE(int(std::count(changed.begin(), changed.end(), true)), 0);
        QCOMPARE((qulonglong)live.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void translucentMeshAndVolumeAreOrderedPerPixel_data() { modes(); }
    void translucentMeshAndVolumeAreOrderedPerPixel()
    {
        QFETCH(TransparencyMode, mode);
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        const bool exact = mode == TransparencyMode::DepthPeeling || mode == TransparencyMode::ABuffer;
        // the slab is a 2 mm thick box seen from the front: one face (the others are culled), 90 mm wide
        struct Case {
            const char* name;
            double z;                       // centre of the slab; its front face is at z + 1
            std::vector<Segment> expected;
        };
        const Segment slab = translucent(0.5, kSlab);
        const std::vector<Case> cases = {
            {"in front of the volume", 40.0, {slab, volume(64)}},
            {"behind the volume", -40.0, {volume(64), slab}},
            {"inside the volume", 3.0, {volume(28), slab, volume(36)}},   // face at z = 4: 32 -> 4, then 4 -> -32
        };
        for (const Case& c : cases) {
            Rig rig;
            QVERIFY(setupRig(rig, mode));
            addBox(rig, {90, 90, 2}, {0, 0, c.z}, {kSlab.r, kSlab.g, kSlab.b, 1}, 0.5f);
            const Image img = render(rig);
            const bool inside = std::string(c.name) == "inside the volume";
            const test::Color centre = at(img, 0), side = at(img, -20, 10);
            if (mode == TransparencyMode::WeightedBlended && !inside) {
                // weighted blended OIT is approximate: right coverage, colours within a loose band
                COMPARE_PIXEL(centre, composite(c.expected), 40);
                COMPARE_PIXEL(side, composite(c.expected), 40);
            } else if (mode == TransparencyMode::WeightedBlended) {
                QVERIFY2(levelsApart(centre, composite(c.expected)) <= 60, qPrintable(describe(centre, composite(c.expected))));
            } else if (inside && !exact) {
                // Sorted: whole objects are ordered by their centres, so a slab inside the volume is drawn entirely
                // over or entirely under it (documented limit); either way both contribute their full coverage
                const bool over = levelsApart(centre, composite({slab, volume(64)})) <= 3;
                const bool under = levelsApart(centre, composite({volume(64), slab})) <= 3;
                QVERIFY2(over || under, qPrintable(QString("%1: %2").arg(c.name, describe(centre, composite({slab, volume(64)})))));
            } else {
                COMPARE_PIXEL(centre, composite(c.expected), 3);
                COMPARE_PIXEL(side, composite(c.expected), 3);
            }
            // beside the volume (x = 40 > 32) only the slab (45 mm half width) is there
            COMPARE_PIXEL(at(img, 40), composite({slab}), 2);
            QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
            if (QTest::currentTestFailed())
                qWarning() << modeName(mode) << c.name;
        }
    }

    void translucentSlabsOnBothSidesAndInsideStayOrdered_data() { exactModes(); }
    void translucentSlabsOnBothSidesAndInsideStayOrdered()
    {
        QFETCH(TransparencyMode, mode);
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig, mode));
        addBox(rig, {90, 90, 2}, {0, 0, 40}, {kSlab.r, kSlab.g, kSlab.b, 1}, 0.5f);       // face at z = 41
        addBox(rig, {90, 90, 2}, {0, 0, 3}, {0.9f, 0.9f, 0.1f, 1}, 0.4f);                  // face at z = 4
        addBox(rig, {90, 90, 2}, {0, 0, -40}, {0.9f, 0.1f, 0.9f, 1}, 0.3f);                // face at z = -39
        const Image img = render(rig);
        const std::vector<Segment> expected = {translucent(0.5, kSlab), volume(37), translucent(0.4, {0.9, 0.9, 0.1}),
                                              volume(36), translucent(0.3, {0.9, 0.1, 0.9})};
        COMPARE_PIXEL(at(img, 0), composite(expected), 4);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void opaqueBoxHidesTheSlabsAndVolumeSamplesBehindIt_data() { exactModes(); }
    void opaqueBoxHidesTheSlabsAndVolumeSamplesBehindIt()
    {
        QFETCH(TransparencyMode, mode);
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig, mode));
        addBox(rig, {20, 20, 20}, {0, 0, -10}, kBoxColour);                                 // z -20..0 inside the volume
        addBox(rig, {90, 90, 2}, {0, 0, 3}, {kSlab.r, kSlab.g, kSlab.b, 1}, 0.5f);          // face at z = 4, in front of it
        addBox(rig, {90, 90, 2}, {0, 0, -40}, {0.9f, 0.1f, 0.9f, 1}, 0.5f);                 // behind the box and volume
        const Image img = render(rig);
        // volume 32 -> 4, the slab, volume 4 -> 0, then the opaque box top: nothing behind it
        COMPARE_PIXEL(at(img, 0), composite({volume(28), translucent(0.5, kSlab), volume(4), opaque(kBox)}), 4);
        // beside the box: volume down to -32, then the magenta slab behind the volume
        COMPARE_PIXEL(at(img, 20, 20),
                      composite({volume(28), translucent(0.5, kSlab), volume(36), translucent(0.5, {0.9, 0.1, 0.9})}), 4);
    }

    // ---- A-buffer ---------------------------------------------------------------------------------------------------
    void aBufferIsExactBeyondThePeelLayerLimit()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig, TransparencyMode::ABuffer));
        rig.scene.setVisible(rig.volumeEntity, false);
        // twelve translucent slabs (more than the 8 layers depth peeling can hold), added in a scrambled order
        std::vector<Segment> expected;
        const int order[12] = {5, 0, 11, 3, 8, 1, 10, 6, 2, 9, 4, 7};
        std::vector<Segment> byDepth(12);
        for (int k : order) {
            const Rgb c{0.1 + 0.07 * k, 0.9 - 0.06 * k, 0.2 + 0.05 * (k % 4)};
            addBox(rig, {90, 90, 2}, {0, 0, 60.0 - 10.0 * k}, {float(c.r), float(c.g), float(c.b), 1}, 0.25f);
            byDepth[static_cast<std::size_t>(k)] = translucent(0.25, c);   // k = 0 is the nearest
        }
        const Image img = render(rig);
        COMPARE_PIXEL(at(img, 0), composite(byDepth), 3);
        COMPARE_PIXEL(at(img, 20, -15), composite(byDepth), 3);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
        QCOMPARE(rig.engine->effectiveTransparency(), TransparencyMode::ABuffer);
    }

    void aBufferWorksWithMultisampling()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        const bool has4 = test::supportsSamples(probe->rhi(), 4);
        probe.reset();
        if (!has4)
            QSKIP("4x MSAA is not supported by this device");
        Rig rig;
        QVERIFY(setupRig(rig, TransparencyMode::ABuffer, 4));
        addBox(rig, {90, 90, 2}, {0, 0, 40}, {kSlab.r, kSlab.g, kSlab.b, 1}, 0.5f);         // face at z = 41
        addBox(rig, {90, 90, 2}, {0, 0, 3}, {0.9f, 0.9f, 0.1f, 1}, 0.4f);                    // face at z = 4, inside
        const Image img = render(rig);
        QCOMPARE(rig.engine->effectiveTransparency(), TransparencyMode::ABuffer);
        const auto expected = composite({translucent(0.5, kSlab), volume(28), translucent(0.4, {0.9, 0.9, 0.1}), volume(36)});
        // also on both diagonals: the faces are two triangles each, their shared edge must not show (no double
        // counting where two triangles cover parts of one pixel)
        for (double d : {-20.0, -10.0, -2.5, 0.0, 2.5, 10.0, 20.0}) {
            COMPARE_PIXEL(at(img, d, d), expected, 4);
            COMPARE_PIXEL(at(img, d, -d), expected, 4);
        }
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void aBufferReportsAndSurvivesOverflow()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig, TransparencyMode::ABuffer, 1, false, 1));   // one node per pixel on average
        for (int k = 0; k < 3; ++k)
            addBox(rig, {200, 200, 2}, {0, 0, 50.0 - 10.0 * k}, {0.2f, 0.4f, 0.9f, 1}, 0.3f);
        for (int i = 0; i < 4; ++i)   // the statistics come back a frame or more later
            (void)render(rig);
        const ABufferStats st = rig.engine->aBufferStats();
        QCOMPARE(st.capacity, std::uint32_t(rig.size * rig.size));
        QVERIFY2(st.droppedFragments > 0, qPrintable(QString::number(st.fragments)));
        QVERIFY(st.fragments > st.capacity);
        QVERIFY(st.overflowFrames > 0);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);

        // a larger pool fits everything; switching it at runtime rebuilds the A-buffer
        rig.engine->setTransparency(TransparencyMode::ABuffer, 4, 16);
        for (int i = 0; i < 4; ++i)
            (void)render(rig);
        const ABufferStats big = rig.engine->aBufferStats();
        QCOMPARE(big.capacity, std::uint32_t(rig.size * rig.size * 16));
        QCOMPARE(big.droppedFragments, 0u);
        QVERIFY(big.fragments > 0);
    }

    // ---- (d) the camera inside the volume ---------------------------------------------------------------------------
    void cameraInsideTheVolumeWithOccluders_data() { modes(); }
    void cameraInsideTheVolumeWithOccluders()
    {
        QFETCH(TransparencyMode, mode);
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig, mode));
        rig.scene.setLocalTransform(rig.camera, Transform::fromTranslation({0, 0, 10}));   // inside; the near plane is at z = 9
        const Image open = render(rig);
        COMPARE_PIXEL(at(open, 0), composite({volume(41)}), 3);                              // 9 -> -32
        addBox(rig, {20, 20, 10}, {0, 0, -15}, kBoxColour);                                  // top face at z = -10
        const Image behind = render(rig);
        COMPARE_PIXEL(at(behind, 0), composite({volume(19), opaque(kBox)}), 3);              // 9 -> -10, then the box
        COMPARE_PIXEL(at(behind, -20, 15), composite({volume(41)}), 3);                      // outside the box's pixels
        addBox(rig, {20, 20, 4}, {0, 0, 4}, {0.9f, 0.6f, 0.1f, 1});                          // between the eye and the rest: top at z = 6
        const Image near = render(rig);
        COMPARE_PIXEL(at(near, 0), composite({volume(3), opaque({0.9, 0.6, 0.1})}), 3);      // 9 -> 6, then the box
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void perspectiveCameraInsideTheVolumeStopsAtTheOccluder()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig, TransparencyMode::Sorted));
        rig.scene.patchComponent<CameraComponent>(rig.camera, [](CameraComponent& c) {
            c.projection = CameraComponent::Projection::Perspective;
            c.fovY = radians(40.0);
        });
        rig.scene.setLocalTransform(rig.camera, Transform::fromTranslation({0, 0, 10}));
        addBox(rig, {30, 30, 10}, {0, 0, -15}, kBoxColour);                                   // top face at z = -10
        const Image img = render(rig);
        COMPARE_PIXEL(at(img, 0), composite({volume(19), opaque(kBox)}), 3);                  // the optical axis: 9 -> -10
        QVERIFY(test::pixelColor(img, 2, 2).red() > 40);                                      // wall of the box ahead: volume only
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    // ---- slice (MPR) mode ---------------------------------------------------------------------------------------------
    void sliceModeIsOccludedAndOccludes_data() { modes(); }
    void sliceModeIsOccludedAndOccludes()
    {
        QFETCH(TransparencyMode, mode);
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig, mode));
        rig.scene.patchComponent<VolumeComponent>(rig.volumeEntity, [](VolumeComponent& v) {
            v.mode = VolumeRenderMode::Slice;
            v.slice.point = {0, 0, 0};
            v.slice.normal = {0, 0, 1};
        });
        const Image plain = render(rig);
        COMPARE_PIXEL(at(plain, 0), composite({opaque(kVolumeColour)}), 2);
        addBox(rig, {20, 20, 10}, {0, 0, 20}, kBoxColour);                                     // z 15..25: in front of the plane
        addBox(rig, {10, 10, 10}, {0, 22, -20}, {0.9f, 0.6f, 0.1f, 1});                        // z -25..-15: behind it
        const Image img = render(rig);
        COMPARE_PIXEL(at(img, 0, 0), composite({opaque(kBox)}), 1);                            // hides the slice
        COMPARE_PIXEL(at(img, 0, 22), composite({opaque(kVolumeColour)}), 2);                  // the slice hides the box behind it
        COMPARE_PIXEL(at(img, -20, 0), composite({opaque(kVolumeColour)}), 2);
        QVERIFY2(changedExactly(changedPixels(img, plain), img.width, img.height, -10, 10, -10, 10),
                 "only the box in front of the slice changes pixels");
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void sliceOutsideTheBoxPartIsClippedByTheOpaqueDepth()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        probe.reset();
        Rig rig;
        QVERIFY(setupRig(rig, TransparencyMode::Sorted));
        rig.scene.patchComponent<VolumeComponent>(rig.volumeEntity, [](VolumeComponent& v) {
            v.mode = VolumeRenderMode::Slice;
            v.slice.point = {0, 0, 0};
            v.slice.normal = {1, 0, 1};     // oblique plane x + z = 0
        });
        addBox(rig, {10, 10, 10}, {-10, 0, 10}, kBoxColour);    // x -15..-5, z 5..15: crosses the plane at x = -10
        const Image img = render(rig);
        // the plane passes through the box between z = 5 and 15 only where x = -z: the box top (z = 15) is in front of it
        COMPARE_PIXEL(at(img, -10), composite({opaque(kBox)}), 1);
        COMPARE_PIXEL(at(img, 10), composite({opaque(kVolumeColour)}), 2);
    }

    // ---- MSAA -----------------------------------------------------------------------------------------------------------
    void multisampledTargetsAreOccludedToo()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        const bool has4 = test::supportsSamples(probe->rhi(), 4);
        probe.reset();
        if (!has4)
            QSKIP("4x MSAA is not supported by this device");
        Rig rig;
        QVERIFY(setupRig(rig, TransparencyMode::Sorted, 4));
        addBox(rig, {20, 20, 20}, {0, 0, 0}, kBoxColour);                                       // z -10..10, inside the volume
        const Image img = render(rig);
        COMPARE_PIXEL(at(img, 0), composite({volume(22), opaque(kBox)}), 3);
        COMPARE_PIXEL(at(img, -20, 15), composite({volume(64)}), 3);
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }

    void unsupportedModesFallBackToSortedOnMultisampledTargets()
    {
        MVX_CONTEXT_OR_SKIP(probe);
        const bool has4 = test::supportsSamples(probe->rhi(), 4);
        probe.reset();
        if (!has4)
            QSKIP("4x MSAA is not supported by this device");
        Rig rig;
        QVERIFY(setupRig(rig, TransparencyMode::DepthPeeling, 4));
        addBox(rig, {90, 90, 2}, {0, 0, 40}, {kSlab.r, kSlab.g, kSlab.b, 1}, 0.5f);
        const Image img = render(rig);
        COMPARE_PIXEL(at(img, 0), composite({translucent(0.5, kSlab), volume(64)}), 3);          // sorted: slab over volume
        QCOMPARE((qulonglong)rig.engine->graphics().validationMessageCount(), (qulonglong)0);
    }
};

QTEST_GUILESS_MAIN(TstVolumeComposite)
#include "tst_volume_composite.moc"
