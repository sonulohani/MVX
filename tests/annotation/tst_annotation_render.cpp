// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Rendering of the visualization primitives on a real Vulkan device (skipped without one). The camera is
// orthographic (160 mm tall, 128 px => 0.8 px/mm) looking down -Z from z = 300; the scene is centred on the
// origin, so a point (x, y) in mm lands on pixel (64 + 0.8 x, 64 - 0.8 y).

#include <QtTest>

#include <GpuTestSupport.hpp>

#include <cmath>
#include <vector>

#include <mvx/annotation/Annotation.hpp>
#include <mvx/rendering/MeshRenderer.hpp>

using namespace mvx;

namespace {

constexpr test::Color kBackground{20, 23, 28};

struct Rig {
    std::unique_ptr<Engine> engine;
    std::unique_ptr<OffscreenTarget> target;
    Scene scene;
    Entity camera;
    int size = 128;
};

bool setupRig(Rig& rig, int samples = 1)
{
    EngineConfig cfg;
    cfg.graphics = test::testGraphicsConfig();
    EngineBuilder builder;
    builder.setConfig(cfg).setLogger(test::testLog().logger());
    builder.addRenderer<MeshRenderer>();
    addAnnotations(builder);
    auto e = builder.build();
    if (!e) {
        qWarning() << QString::fromStdString(e.error().message);
        return false;
    }
    rig.engine = std::move(e).value();
    if (samples > 1 && !test::supportsSamples(rig.engine->graphics().rhi(), samples))
        return false;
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
    return true;
}

Image render(Rig& rig, std::uint32_t layerMask = 0xFFFFFFFFu)
{
    Image out;
    RenderOptions opts;
    opts.layerMask = layerMask;
    opts.readback = [&](Image img) { out = std::move(img); };
    auto stats = rig.engine->render(rig.scene, rig.camera, RenderTargetInfo::fromOffscreen(*rig.target), opts);
    if (!stats.ok())
        qWarning() << QString::fromStdString(stats.error().message);
    return out;
}

test::Color at(const Image& img, double xMm, double yMm = 0.0)
{
    return test::pixelColor(img, static_cast<int>(std::lround(64 + 0.8 * xMm)), static_cast<int>(std::lround(64 - 0.8 * yMm)));
}

int channelDistance(const test::Color& a, const test::Color& b)
{
    return std::max({std::abs(a.red() - b.red()), std::abs(a.green() - b.green()), std::abs(a.blue() - b.blue())});
}

bool isBackground(const test::Color& c) { return channelDistance(c, kBackground) <= 2; }

QString describe(const test::Color& got, const test::Color& want)
{
    return QStringLiteral("got (%1,%2,%3) expected (%4,%5,%6)")
        .arg(got.red()).arg(got.green()).arg(got.blue()).arg(want.red()).arg(want.green()).arg(want.blue());
}

#define COMPARE_COLOR(got, want, tol) QVERIFY2(channelDistance((got), (want)) <= (tol), qPrintable(describe((got), (want))))

/// Pixels that are not background inside the pixel rectangle [x0, x1) x [y0, y1).
int litPixels(const Image& img, int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = std::max(y0, 0); y < std::min(y1, img.height); ++y)
        for (int x = std::max(x0, 0); x < std::min(x1, img.width); ++x)
            n += !isBackground(test::pixelColor(img, x, y));
    return n;
}
int litPixels(const Image& img) { return litPixels(img, 0, 0, img.width, img.height); }

Entity addBox(Rig& rig, Vec3 size, Vec3 centre, Vec4f colour)
{
    auto mesh = rig.engine->meshLibrary()->add(primitives::makeBox(size));
    const Entity e = rig.scene.createEntity("box");
    rig.scene.addComponent<MeshComponent>(e, MeshComponent{mesh.value()});
    MaterialComponent m;
    m.shading = ShadingModel::Unlit;
    m.baseColor = colour;
    rig.scene.addComponent<MaterialComponent>(e, m);
    rig.scene.setLocalTransform(e, Transform::fromTranslation(centre));
    return e;
}

template<class C>
Entity add(Rig& rig, const C& component, const char* name = "primitive")
{
    const Entity e = rig.scene.createEntity(name);
    rig.scene.addComponent<C>(e, component);
    return e;
}

} // namespace

class AnnotationRenderTests : public QObject {
    Q_OBJECT
private slots:
    void init()
    {
        Rig probe;
        if (!setupRig(probe))
            QSKIP("no Vulkan device available");
    }

    void emptySceneDrawsNothing()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        const Image img = render(rig);
        QCOMPARE(litPixels(img), 0);
    }

    void pointsDiscRingCross()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        PointViewComponent c;
        c.haloPixels = 0;
        c.sizePixels = 16.f;
        c.color = {1, 0, 0, 1};
        c.showLabels = false;
        c.add({-30, 0, 0});
        c.add({0, 0, 0});
        c.add({30, 0, 0});
        c.points[1].color = {0, 1, 0, 1};   // per point colour
        add(rig, c);
        const Image img = render(rig);
        COMPARE_COLOR(at(img, -30), (test::Color{255, 0, 0}), 3);
        COMPARE_COLOR(at(img, 0), (test::Color{0, 255, 0}), 3);
        COMPARE_COLOR(at(img, 30), (test::Color{255, 0, 0}), 3);
        QVERIFY(isBackground(at(img, 15)));                       // nothing between the markers
        QVERIFY(isBackground(at(img, -30, 20)));                  // 16 px disc: radius 8 px = 10 mm
        // constant pixel size: a disc has the same footprint whatever the zoom; check its extent: radius 8 px
        const int row = 64;
        int width = 0;
        for (int x = 0; x < 128; ++x)
            width += channelDistance(test::pixelColor(img, x, row), test::Color{255, 0, 0}) < 40 && x < 50;
        QVERIFY(width >= 15 && width <= 17);

        rig.scene.patchComponent<PointViewComponent>(rig.scene.findByName("primitive"), [](PointViewComponent& p) {
            p.style = PointStyle::Ring;
            p.sizePixels = 20.f;
        });
        const Image ring = render(rig);
        // the centre of a ring is empty, its rim is not
        QVERIFY(isBackground(test::pixelColor(ring, int(64 - 24), 64)));            // centre of the left marker
        QVERIFY(!isBackground(test::pixelColor(ring, int(64 - 24 + 9), 64)));       // on the rim (radius ~9..10 px)

        rig.scene.patchComponent<PointViewComponent>(rig.scene.findByName("primitive"), [](PointViewComponent& p) {
            p.style = PointStyle::Cross;
            p.sizePixels = 20.f;
        });
        const Image cross = render(rig);
        QVERIFY(!isBackground(test::pixelColor(cross, 64 - 24, 64)));               // centre of the plus
        QVERIFY(!isBackground(test::pixelColor(cross, 64 - 24 + 8, 64)));           // arm
        QVERIFY(isBackground(test::pixelColor(cross, 64 - 24 + 7, 64 - 7)));        // between the arms
    }

    void lineAndDash()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        LineViewComponent c;
        c.start = {-40, 0, 0};
        c.end = {40, 0, 0};
        c.color = {0, 1, 0, 1};
        c.widthPixels = 6.f;
        add(rig, c);
        const Image solid = render(rig);
        COMPARE_COLOR(at(solid, 0), (test::Color{0, 255, 0}), 3);
        COMPARE_COLOR(at(solid, -38), (test::Color{0, 255, 0}), 3);
        QVERIFY(isBackground(at(solid, 0, 8)));            // 6 px wide: +-3 px = +-3.75 mm
        QVERIFY(isBackground(at(solid, 60)));              // beyond the end (plus the round cap)
        QVERIFY(isBackground(test::pixelColor(solid, 64, 64 - 8)));
        int solidRun = 0;
        for (int x = 40; x < 90; ++x)
            solidRun += !isBackground(test::pixelColor(solid, x, 64));
        QCOMPARE(solidRun, 50);

        rig.scene.patchComponent<LineViewComponent>(rig.scene.findByName("primitive"),
                                                    [](LineViewComponent& l) { l.dashPixels = 16.f; });
        const Image dashed = render(rig);
        int gaps = 0, filled = 0;
        for (int x = 40; x < 90; ++x)
            (isBackground(test::pixelColor(dashed, x, 64)) ? gaps : filled)++;
        QVERIFY2(gaps > 10 && filled > 10, "dashed: roughly half on, half off");

        // extension: the line grows past its end points
        rig.scene.patchComponent<LineViewComponent>(rig.scene.findByName("primitive"), [](LineViewComponent& l) {
            l.dashPixels = 0;
            l.extendEndMm = 30;
        });
        const Image extended = render(rig);
        COMPARE_COLOR(at(extended, 60), (test::Color{0, 255, 0}), 3);
    }

    void polylineAndClosedContour()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        PolylineViewComponent c;
        c.points = {{-30, -30, 0}, {30, -30, 0}, {30, 30, 0}, {-30, 30, 0}};
        c.closed = true;
        c.color = {0, 0, 1, 1};
        c.widthPixels = 4.f;
        add(rig, c);
        const Image img = render(rig);
        COMPARE_COLOR(at(img, 0, -30), (test::Color{0, 0, 255}), 3);     // bottom side
        COMPARE_COLOR(at(img, -30, 0), (test::Color{0, 0, 255}), 3);     // closing side
        QVERIFY(isBackground(at(img, 0, 0)));                            // hollow
        rig.scene.patchComponent<PolylineViewComponent>(rig.scene.findByName("primitive"),
                                                        [](PolylineViewComponent& p) { p.closed = false; });
        const Image open = render(rig);
        QVERIFY(!isBackground(at(open, 30, 0)));
        QVERIFY(isBackground(at(open, -30, 0)));                         // the closing segment is gone
    }

    void planeFillIsTranslucent()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        PlaneViewComponent c;
        c.center = {0, 0, 0};
        c.normal = {0, 0, 1};
        c.width = 60;
        c.height = 60;
        c.fillColor = {1, 0, 0, 0.5f};
        c.borderWidthPixels = 0;
        c.showNormal = false;
        c.depth = DepthMode::OnTop;
        add(rig, c);
        const Image img = render(rig);
        // 50% red over the background
        COMPARE_COLOR(at(img, 0), (test::Color{int(std::lround(0.5 * 255 + 0.5 * 20)), int(std::lround(0.5 * 23)), int(std::lround(0.5 * 28))}), 4);
        QVERIFY(isBackground(at(img, 40)));                              // outside the 60 mm patch
        QVERIFY(!isBackground(at(img, 25)));
    }

    void depthTestHidesBehindMeshes()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        addBox(rig, {40, 40, 10}, {0, 0, 50}, {0.2f, 0.2f, 0.9f, 1});   // between the camera and the points
        PointViewComponent c;
        c.haloPixels = 0;
        c.sizePixels = 12.f;
        c.showLabels = false;
        c.add({0, 0, 0});                                                 // behind the box
        c.add({60, 0, 0});                                                // beside the box
        c.depth = DepthMode::Test;
        const Entity e = add(rig, c);
        Image img = render(rig);
        COMPARE_COLOR(at(img, 0), (test::Color{51, 51, 230}), 3);        // the box wins
        COMPARE_COLOR(at(img, 60), (test::Color{255, 69, 56}), 3);       // default colour, not occluded

        rig.scene.patchComponent<PointViewComponent>(e, [](PointViewComponent& p) { p.depth = DepthMode::OnTop; });
        img = render(rig);
        COMPARE_COLOR(at(img, 0), (test::Color{255, 69, 56}), 3);        // drawn over the box
    }

    void textIsDrawnAroundItsAnchor()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        TextViewComponent t;
        t.text = "HKA 176.5";
        t.position = {0, 0, 0};
        t.hAlign = HAlign::Center;
        t.vAlign = VAlign::Middle;
        t.sizePixels = 14.f;
        add(rig, t);
        const Image img = render(rig);
        const auto [w, h] = measureText(t.text, t.sizePixels);
        const int lit = litPixels(img);
        QVERIFY2(lit > 60, "the text has ink");
        // all ink within the measured box (plus the stroke width)
        const int x0 = int(64 - w / 2 - 3), x1 = int(64 + w / 2 + 3), y0 = int(64 - h / 2 - 3), y1 = int(64 + h / 2 + 3);
        QCOMPARE(litPixels(img, x0, y0, x1, y1), lit);
        // and it spans most of the box horizontally
        int minX = 128, maxX = 0;
        for (int y = 0; y < 128; ++y)
            for (int x = 0; x < 128; ++x)
                if (!isBackground(test::pixelColor(img, x, y))) {
                    minX = std::min(minX, x);
                    maxX = std::max(maxX, x);
                }
        QVERIFY(maxX - minX >= int(w) - 6);

        rig.scene.patchComponent<TextViewComponent>(rig.scene.findByName("primitive"), [](TextViewComponent& c) {
            c.background = {0, 0, 0, 1};
            c.color = {1, 1, 1, 1};
        });
        const Image plated = render(rig);
        // the black plate is a visible (non-background) region wider than the text
        QVERIFY(litPixels(plated) > lit);
        COMPARE_COLOR(test::pixelColor(plated, 64 - int(w / 2) - 2, 64), (test::Color{0, 0, 0}), 3);
    }

    void screenSpaceTextStaysInItsCorner()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        TextViewComponent t;
        t.text = "ID 4711";
        t.screenSpace = true;
        t.corner = ViewCorner::TopLeft;
        t.marginPixels = 6.f;
        t.sizePixels = 14.f;
        add(rig, t);
        const Image img = render(rig);
        QVERIFY(litPixels(img, 0, 0, 64, 30) > 30);
        QCOMPARE(litPixels(img, 0, 30, 128, 128), 0);
        QCOMPARE(litPixels(img, 92, 0, 128, 30), 0);     // 7 characters at 14 px = 82 px wide, after a 6 px margin

        rig.scene.patchComponent<TextViewComponent>(rig.scene.findByName("primitive"),
                                                    [](TextViewComponent& c) { c.corner = ViewCorner::BottomRight; });
        const Image br = render(rig);
        QVERIFY(litPixels(br, 64, 98, 128, 128) > 30);
        QCOMPARE(litPixels(br, 0, 0, 128, 98), 0);
        QCOMPARE(litPixels(br, 0, 0, 36, 128), 0);
    }

    void arrowHeadAndShaft()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        ArrowViewComponent a;
        a.start = {-40, 0, 0};
        a.end = {40, 0, 0};
        a.color = {0, 1, 0, 1};
        a.shaftWidthPixels = 4.f;
        a.headLengthMm = 20;
        a.headRadiusMm = 8;
        add(rig, a);
        const Image img = render(rig);
        COMPARE_COLOR(at(img, -20), (test::Color{0, 255, 0}), 3);                 // the shaft
        // the cone head is wider than the shaft: 8 mm radius = 6.4 px at its base, the shaft only 2 px
        QVERIFY(!isBackground(at(img, 25, 4)));
        QVERIFY(isBackground(at(img, -20, 4)));
        QVERIFY(isBackground(at(img, 50)));                                       // nothing past the tip
        // the head is a lit cone: the specular term of the headlight tints it, the unlit shaft stays pure green
        QVERIFY(at(img, 30, 0).red() > 0);
        QCOMPARE(at(img, -20, 0).red(), 0);
    }

    void scalarFieldColoursAndHidesLinesBehind()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        auto mesh = std::make_shared<TriangleMesh>(primitives::makeBox({60, 60, 10}));
        ScalarFieldViewComponent c;
        c.mesh = mesh;
        c.colormap = Colormap::Grayscale;
        c.rangeMin = 0;
        c.rangeMax = 1;
        c.scalars.assign(mesh->positions.size(), 0.5f);
        c.showLegend = false;
        add(rig, c);
        // a depth-tested line behind the surface
        LineViewComponent l;
        l.start = {-40, 0, -50};
        l.end = {40, 0, -50};
        l.color = {1, 0, 0, 1};
        l.widthPixels = 4.f;
        l.depth = DepthMode::Test;
        add(rig, l);
        const Image img = render(rig);
        // headlight, front face: 0.5 * (0.3 + 0.7) + 0.08 (specular term)
        COMPARE_COLOR(at(img, 0), (test::Color{148, 148, 148}), 8);
        COMPARE_COLOR(at(img, 0, 20), at(img, 0, -20), 2);        // flat shading across the face
        COMPARE_COLOR(at(img, 38, 0), (test::Color{255, 0, 0}), 3);   // the line shows beside the box
        COMPARE_COLOR(at(img, 0, 0), (test::Color{148, 148, 148}), 8);   // ...but not through it
        QVERIFY(isBackground(at(img, 0, 50)));
    }

    void scalarFieldGradientAndLegend()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        // a plate whose vertices carry the x coordinate: dark on the left, bright on the right
        TriangleMesh plate;
        plate.positions = {{-40, -40, 0}, {40, -40, 0}, {40, 40, 0}, {-40, 40, 0}};
        plate.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
        plate.indices = {0, 1, 2, 0, 2, 3};
        ScalarFieldViewComponent c;
        c.mesh = std::make_shared<TriangleMesh>(std::move(plate));
        c.scalars = {0.f, 1.f, 1.f, 0.f};
        c.colormap = Colormap::Grayscale;
        c.legendTitle = "Distance";
        c.legendCorner = ViewCorner::TopRight;
        add(rig, c);
        const Image img = render(rig);
        QVERIFY(at(img, -30).red() < at(img, 0).red());
        QVERIFY(at(img, 0).red() < at(img, 30).red());
        // the colour bar is in the top-right corner: bright pixels in a narrow vertical strip
        QVERIFY(litPixels(img, 100, 0, 128, 70) > 100);
    }

    void scalarFieldTranslucentBlends()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        TriangleMesh plate;
        plate.positions = {{-40, -40, 0}, {40, -40, 0}, {40, 40, 0}, {-40, 40, 0}};
        plate.normals = {{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}};
        plate.indices = {0, 1, 2, 0, 2, 3};
        ScalarFieldViewComponent c;
        c.mesh = std::make_shared<TriangleMesh>(std::move(plate));
        c.scalars = {1.f, 1.f, 1.f, 1.f};
        c.rangeMin = 0;
        c.rangeMax = 1;
        c.colormap = Colormap::Grayscale;
        c.opacity = 0.5f;
        c.showLegend = false;
        add(rig, c);
        const Image img = render(rig);
        // white (lit: clamps to 255) at half opacity over the background
        COMPARE_COLOR(at(img, 0), (test::Color{137, 139, 141}), 6);
    }

    void pointCloudSmallAndLarge()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        PointCloudViewComponent c;
        c.positions = {{-30, 0, 0}, {0, 0, 0}, {30, 0, 0}};
        c.scalars = {0, 5, 10};
        c.colormap = Colormap::Grayscale;
        c.sizePixels = 10.f;
        c.depth = DepthMode::OnTop;
        const Entity e = add(rig, c);
        Image img = render(rig);
        QVERIFY(at(img, -30).red() < 30);                 // lowest scalar: black
        QVERIFY(at(img, 30).red() > 225);                 // highest: white
        QVERIFY(at(img, 0).red() > 100 && at(img, 0).red() < 160);

        // > 4096 points go through the cached static buffers; they are drawn in later frames too
        rig.scene.patchComponent<PointCloudViewComponent>(e, [](PointCloudViewComponent& p) {
            p.scalars.clear();
            p.positions.clear();
            p.color = {1, 1, 0, 1};
            p.sizePixels = 3.f;
            for (int i = 0; i < 80; ++i)
                for (int j = 0; j < 80; ++j)
                    p.positions.push_back({-45.f + float(i) * 90.f / 79.f, -45.f + float(j) * 90.f / 79.f, 0.f});
        });
        for (int frame = 0; frame < 3; ++frame) {
            img = render(rig);
            QVERIFY(litPixels(img) > 1500);
            COMPARE_COLOR(at(img, -45, -45), (test::Color{255, 255, 0}), 8);
            COMPARE_COLOR(at(img, 45, 45), (test::Color{255, 255, 0}), 8);
        }
    }

    void largeScalarFieldUsesCachedBuffers()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        auto mesh = std::make_shared<TriangleMesh>(primitives::makeSphere(35.0, 96, 64));   // > 4096 vertices
        QVERIFY(mesh->positions.size() > 4096);
        ScalarFieldViewComponent c;
        c.mesh = mesh;
        c.scalars.resize(mesh->positions.size());
        for (std::size_t i = 0; i < c.scalars.size(); ++i)
            c.scalars[i] = mesh->positions[i].x;   // left-to-right gradient
        c.rangeMin = -35;
        c.rangeMax = 35;
        c.colormap = Colormap::Jet;
        c.showLegend = false;
        add(rig, c);
        for (int frame = 0; frame < 3; ++frame) {
            const Image img = render(rig);
            const auto left = at(img, -25), right = at(img, 25);
            QVERIFY(left.blue() > left.red());     // Jet: blue end
            QVERIFY(right.red() > right.blue());   // red end
            QVERIFY(isBackground(at(img, 0, 50)));
        }
    }

    void orientationMarkerFollowsTheCornerAndTheCamera()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        OrientationMarkerComponent m;
        m.corner = ViewCorner::BottomLeft;
        m.sizePixels = 50.f;
        m.marginPixels = 4.f;
        add(rig, m);
        const Image img = render(rig);
        QVERIFY(litPixels(img, 0, 128 - 60, 60, 128) > 100);
        QCOMPARE(litPixels(img, 60, 0, 128, 128), 0);
        QCOMPARE(litPixels(img, 0, 0, 60, 128 - 60), 0);

        // the camera looks down -Z: world +X (patient left in LPS) points right, +Y up. The red X axis
        // (colour ~ (242, 77, 77)) is therefore horizontal: right of the widget centre, same row.
        const int cx = 4 + 25, cy = 128 - 4 - 25;
        const auto onXAxis = test::pixelColor(img, cx + 12, cy);
        QVERIFY2(onXAxis.red() > 180 && onXAxis.green() < 120, qPrintable(describe(onXAxis, test::Color{242, 77, 77})));
        const auto onYAxis = test::pixelColor(img, cx, cy - 12);
        QVERIFY2(onYAxis.green() > 150 && onYAxis.red() < 150, qPrintable(describe(onYAxis, test::Color{89, 217, 89})));

        // turn the camera about Y by 90 degrees: the X axis now points towards the camera and shortens to a dot
        rig.scene.setLocalTransform(rig.camera, Transform{{300, 0, 0}, quatFromAxisAngle({0, 1, 0}, radians(90)), {1, 1, 1}});
        const Image side = render(rig);
        const auto xNow = test::pixelColor(side, cx + 12, cy);
        QVERIFY(!(xNow.red() > 180 && xNow.green() < 120));
        // the Z axis (blue) now runs horizontally: from the +x camera, world +Z is to the left of the image
        const auto zNow = test::pixelColor(side, cx - 12, cy);
        QVERIFY2(zNow.blue() > 150, qPrintable(describe(zNow, test::Color{102, 153, 255})));
    }

    void gizmoHasConstantPixelSize()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        TransformGizmoComponent g;
        g.position = {0, 0, 0};
        g.sizePixels = 50.f;
        const Entity e = add(rig, g);
        Image img = render(rig);
        const auto x = test::pixelColor(img, 64 + 25, 64);                 // along the red X axis
        QVERIFY2(x.red() > 200 && x.green() < 110, qPrintable(describe(x, test::Color{242, 64, 64})));
        const auto y = test::pixelColor(img, 64, 64 - 25);                  // up the green Y axis
        QVERIFY2(y.green() > 180 && y.red() < 130, qPrintable(describe(y, test::Color{89, 217, 77})));
        QVERIFY(isBackground(test::pixelColor(img, 64 + 60, 64)));          // 50 px long: nothing beyond

        // zooming the camera must not change the handle size
        rig.scene.patchComponent<CameraComponent>(rig.camera, [](CameraComponent& c) { c.orthoHeight = 80.0; });
        img = render(rig);
        const auto x2 = test::pixelColor(img, 64 + 25, 64);
        QVERIFY(x2.red() > 200 && x2.green() < 110);
        QVERIFY(isBackground(test::pixelColor(img, 64 + 60, 64)));

        // highlight colour on the hovered handle
        rig.scene.patchComponent<TransformGizmoComponent>(e, [](TransformGizmoComponent& c) { c.hovered = GizmoHandle::X; });
        img = render(rig);
        const auto hot = test::pixelColor(img, 64 + 25, 64);
        QVERIFY2(hot.green() > 180 && hot.red() > 230, qPrintable(describe(hot, test::Color{255, 230, 64})));

        // rotate mode: rings instead of axes; the X axis point is no longer on the arrow
        rig.scene.patchComponent<TransformGizmoComponent>(e, [](TransformGizmoComponent& c) {
            c.mode = GizmoMode::Rotate;
            c.hovered = GizmoHandle::None;
        });
        img = render(rig);
        QVERIFY(litPixels(img) > 300);
        QVERIFY(isBackground(test::pixelColor(img, 64 + 20, 64 - 3)));      // inside the ring, off the axes
    }

    void measurementDrawsLineAndLabel()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        MeasurementViewComponent m;
        m.type = MeasurementType::Distance;
        m.points = {{-40, 0, 0}, {40, 0, 0}};
        m.color = {1, 1, 0, 1};
        m.widthPixels = 3.f;
        add(rig, m);
        const Image img = render(rig);
        COMPARE_COLOR(at(img, 0), (test::Color{255, 255, 0}), 3);
        COMPARE_COLOR(at(img, -40), (test::Color{255, 255, 0}), 3);          // end point marker
        // the label ("80.0 mm") sits above the middle of the line
        QVERIFY(litPixels(img, 40, 64 - 40, 88, 64 - 6) > 40);
        QCOMPARE(litPixels(img, 0, 64 + 8, 128, 128), 0);                    // nothing below the line

        rig.scene.patchComponent<MeasurementViewComponent>(rig.scene.findByName("primitive"),
                                                           [](MeasurementViewComponent& c) { c.showLabel = false; });
        const Image bare = render(rig);
        QCOMPARE(litPixels(bare, 40, 64 - 40, 88, 64 - 6), 0);
    }

    void angleMeasurementDrawsArms()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        MeasurementViewComponent m;
        m.type = MeasurementType::Angle;
        m.points = {{40, 0, 0}, {0, 0, 0}, {0, 40, 0}};
        m.color = {0, 1, 1, 1};
        m.showPoints = false;
        m.showLabel = false;
        add(rig, m);
        const Image img = render(rig);
        COMPARE_COLOR(at(img, 30, 0), (test::Color{0, 255, 255}), 3);      // arm 1
        COMPARE_COLOR(at(img, 0, 30), (test::Color{0, 255, 255}), 3);      // arm 2
        // the arc at radius 0.35 * 40 = 14 mm, 45 degrees: (9.9, 9.9)
        COMPARE_COLOR(at(img, 9.9, 9.9), (test::Color{0, 255, 255}), 40);
        QVERIFY(isBackground(at(img, 25, 25)));
    }

    void areaMeasurementFills()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        MeasurementViewComponent m;
        m.type = MeasurementType::Area;
        m.points = {{-30, -30, 0}, {30, -30, 0}, {30, 30, 0}, {-30, 30, 0}};
        m.showLabel = false;
        m.showPoints = false;
        add(rig, m);
        const Image img = render(rig);
        QVERIFY(!isBackground(at(img, 0, 15)));      // tinted fill
        QVERIFY(isBackground(at(img, 0, 45)));
    }

    void crosshairLinesAndPlanes()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        CrosshairViewComponent c;
        c.position = {10, 20, 0};
        c.halfLengthMm = 100;
        c.showCenter = false;
        c.colorX = {1, 0, 0, 1};
        c.colorY = {0, 1, 0, 1};
        c.widthPixels = 3.f;
        const Entity e = add(rig, c);
        Image img = render(rig);
        COMPARE_COLOR(at(img, -50, 20), (test::Color{255, 0, 0}), 3);       // the X line (horizontal through y = 20)
        COMPARE_COLOR(at(img, 10, -50), (test::Color{0, 255, 0}), 3);       // the Y line (vertical through x = 10)
        QVERIFY(isBackground(at(img, -50, -20)));

        // moving the position moves the lines
        rig.scene.patchComponent<CrosshairViewComponent>(e, [](CrosshairViewComponent& p) { p.position = {-20, -10, 0}; });
        img = render(rig);
        COMPARE_COLOR(at(img, 40, -10), (test::Color{255, 0, 0}), 3);
        COMPARE_COLOR(at(img, -20, 40), (test::Color{0, 255, 0}), 3);

        // a gap leaves the middle open
        rig.scene.patchComponent<CrosshairViewComponent>(e, [](CrosshairViewComponent& p) {
            p.position = {0, 0, 0};
            p.gapMm = 15;
        });
        img = render(rig);
        QVERIFY(isBackground(at(img, 5, 0)));
        COMPARE_COLOR(at(img, 25, 0), (test::Color{255, 0, 0}), 3);
    }

    void layerMaskSelectsPrimitives()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        PointViewComponent c;
        c.haloPixels = 0;
        c.showLabels = false;
        c.sizePixels = 14.f;
        c.add({0, 0, 0});
        const Entity e = add(rig, c);
        rig.scene.addComponent<RenderLayerComponent>(e, RenderLayerComponent{0x4u});
        QVERIFY(isBackground(at(render(rig, 0x1u), 0)));
        QVERIFY(!isBackground(at(render(rig, 0x4u), 0)));
        QVERIFY(!isBackground(at(render(rig), 0)));
    }

    void hiddenEntitiesAreNotDrawnAndPriorityOrders()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        PointViewComponent a;
        a.haloPixels = 0;
        a.showLabels = false;
        a.sizePixels = 30.f;
        a.color = {1, 0, 0, 1};
        a.add({0, 0, 0});
        PointViewComponent b = a;
        b.color = {0, 0, 1, 1};
        const Entity ea = add(rig, a, "red"), eb = add(rig, b, "blue");
        // equal priority: the later-registered item is drawn last (the entity creation order)
        rig.scene.addComponent<RenderPropertiesComponent>(ea, RenderPropertiesComponent{1.f, false, 5});
        COMPARE_COLOR(at(render(rig), 0), (test::Color{255, 0, 0}), 3);   // higher priority = on top
        rig.scene.addComponent<RenderPropertiesComponent>(ea, RenderPropertiesComponent{1.f, false, -5});
        COMPARE_COLOR(at(render(rig), 0), (test::Color{0, 0, 255}), 3);
        rig.scene.setVisible(eb, false);
        COMPARE_COLOR(at(render(rig), 0), (test::Color{255, 0, 0}), 3);
        rig.scene.setVisible(ea, false);
        QVERIFY(isBackground(at(render(rig), 0)));
    }

    void worksWithMultisampling()
    {
        Rig rig;
        if (!setupRig(rig, 4))
            QSKIP("4x MSAA not supported");
        PointViewComponent c;
        c.haloPixels = 0;
        c.showLabels = false;
        c.sizePixels = 20.f;
        c.add({0, 0, 0});
        add(rig, c);
        LineViewComponent l;
        l.start = {-40, -30, 0};
        l.end = {40, -30, 0};
        add(rig, l);
        PlaneViewComponent p;
        p.center = {0, 30, 0};
        p.width = 40;
        p.height = 20;
        add(rig, p);
        const Image img = render(rig);
        QVERIFY(!isBackground(at(img, 0)));
        QVERIFY(!isBackground(at(img, 0, -30)));
        QVERIFY(!isBackground(at(img, 0, 30)));
    }

    void survivesGpuResourceRelease()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        PointViewComponent c;
        c.haloPixels = 0;
        c.showLabels = false;
        c.sizePixels = 20.f;
        c.add({0, 0, 0});
        add(rig, c);
        QVERIFY(!isBackground(at(render(rig), 0)));
        rig.engine->releaseGpuResources();
        rig.engine->restoreGpuResources();
        QVERIFY(!isBackground(at(render(rig), 0)));
    }

    void manyItemsGrowTheUniformBuffer()
    {
        Rig rig;
        QVERIFY(setupRig(rig));
        for (int i = 0; i < 100; ++i) {
            PointViewComponent c;
            c.haloPixels = 0;
            c.showLabels = false;
            c.sizePixels = 4.f;
            c.add({-45.0 + 0.9 * i, -45.0 + 0.9 * i, 0});
            add(rig, c);
        }
        const Image img = render(rig);
        QVERIFY(litPixels(img) > 300);
    }
};

QTEST_APPLESS_MAIN(AnnotationRenderTests)
#include "tst_annotation_render.moc"
