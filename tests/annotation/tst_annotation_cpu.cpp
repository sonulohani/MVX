// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// CPU-only tests of the visualization primitives: measurement values, text layout, extracted geometry, the
// view projector, the transform gizmo's drag mathematics, CrosshairSync, colormaps and surface distances.

#include <QtTest>

#include <cmath>

#include <mvx/annotation/Annotation.hpp>
#include <mvx/annotation/CrosshairSync.hpp>
#include <mvx/annotation/SurfaceDistance.hpp>
#include <mvx/annotation/TransformGizmo.hpp>
#include <mvx/annotation/ViewProjector.hpp>
#include <mvx/rendering/SceneExtractor.hpp>

using namespace mvx;

namespace {

ExtractContext contextFor(const Scene& scene, Entity e)
{
    return ExtractContext{scene, e, scene.getWorldTransform(e)};
}

bool near(const Vec3& a, const Vec3& b, double eps = 1e-6)
{
    return length(a - b) < eps;
}

/// A perspective camera at (0, 0, 500) looking down -Z, 800x600.
struct View {
    Scene scene;
    Entity camera;
    ViewProjector proj = ViewProjector::fromParts(Mat4{}, CameraComponent{}, Size(800, 600));
    explicit View(bool ortho = false)
    {
        camera = scene.createEntity("camera");
        CameraComponent c;
        if (ortho) {
            c.projection = CameraComponent::Projection::Orthographic;
            c.orthoHeight = 300;
        }
        scene.addComponent<CameraComponent>(camera, c);
        scene.setLocalTransform(camera, Transform::fromTranslation({0, 0, 500}));
        proj = *ViewProjector::fromCamera(scene, camera, Size(800, 600));
    }
};

} // namespace

class AnnotationCpuTests : public QObject {
    Q_OBJECT
private slots:
    void colormapEndpoints()
    {
        const Vec4f lo = colormapColor(Colormap::Jet, 0.f), hi = colormapColor(Colormap::Jet, 1.f);
        QVERIFY(lo.z > lo.x);           // dark blue
        QVERIFY(hi.x > hi.z);           // dark red
        const Vec4f mid = colormapColor(Colormap::CoolWarm, 0.5f);
        QVERIFY(std::abs(mid.x - mid.y) < 0.05f && std::abs(mid.y - mid.z) < 0.05f);   // neutral middle
        QCOMPARE(colormapColor(Colormap::Grayscale, 0.25f).x, 0.25f);
        QCOMPARE(colormapColor(Colormap::Viridis, -3.f), colormapColor(Colormap::Viridis, 0.f));   // clamped
        QCOMPARE(colormapColor(Colormap::Viridis, 7.f), colormapColor(Colormap::Viridis, 1.f));
        const Vec4f nan = colormapColor(Colormap::Jet, std::nanf(""));
        QCOMPARE(nan.x, 0.5f);
    }

    void measurementValues()
    {
        MeasurementViewComponent d;
        d.type = MeasurementType::Distance;
        d.points = {{0, 0, 0}, {3, 4, 0}};
        QCOMPARE(*measurementValue(d), 5.0);
        QCOMPARE(measurementText(d), std::string("5.0 mm"));
        d.decimals = 2;
        d.prefix = "d=";
        QCOMPARE(measurementText(d), std::string("d=5.00 mm"));

        // the entity transform applies: a 2x scale doubles the distance
        QCOMPARE(*measurementValue(d, scaling({2, 2, 2})), 10.0);

        MeasurementViewComponent a;
        a.type = MeasurementType::Angle;
        a.points = {{10, 0, 0}, {0, 0, 0}, {0, 10, 0}};
        QVERIFY(std::abs(*measurementValue(a) - 90.0) < 1e-9);
        a.points = {{10, 0, 0}, {0, 0, 0}, {10, 10, 0}};
        QVERIFY(std::abs(*measurementValue(a) - 45.0) < 1e-9);
        QCOMPARE(measurementText(a), std::string("45.0\xC2\xB0"));

        MeasurementViewComponent l;
        l.type = MeasurementType::PolylineLength;
        l.points = {{0, 0, 0}, {10, 0, 0}, {10, 5, 0}};
        QCOMPARE(*measurementValue(l), 15.0);

        MeasurementViewComponent area;
        area.type = MeasurementType::Area;
        area.points = {{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}};
        QVERIFY(std::abs(*measurementValue(area) - 100.0) < 1e-9);
        area.points = {{0, 0, 5}, {10, 0, 5}, {0, 10, 5}};   // a tilted/offset triangle: 50
        QVERIFY(std::abs(*measurementValue(area) - 50.0) < 1e-9);
        QVERIFY(measurementText(area).ends_with("mm\xC2\xB2"));

        d.points = {{0, 0, 0}};
        QVERIFY(!measurementValue(d).has_value());
        QVERIFY(measurementText(d).empty());
    }

    void textMeasurement()
    {
        const auto [w1, h1] = measureText("A", 14.f);
        QCOMPARE(h1, 14.f);
        QCOMPARE(w1, 10.f);   // 5 glyph pixels at 2 px each
        const auto [w3, h3] = measureText("ABC", 14.f);
        QCOMPARE(w3, 34.f);   // (3 * 6 - 1) * 2
        QCOMPARE(h3, 14.f);
        const auto [w2, h2] = measureText("AB\nC", 14.f);
        QCOMPARE(w2, 22.f);
        QCOMPARE(h2, 32.f);   // 9 + 7 glyph pixels
        QCOMPARE(measureText("", 14.f).first, 0.f);
    }

    void pointExtraction()
    {
        Scene scene;
        const Entity e = scene.createEntity("landmarks");
        scene.setLocalTransform(e, Transform::fromTranslation({100, 0, 0}));
        PointViewComponent c;
        c.add({1, 2, 3}, "Head");
        c.add({4, 5, 6});
        c.style = PointStyle::Disc;
        c.haloPixels = 0;
        scene.addComponent<PointViewComponent>(e, c);
        const auto item = annotation_extractors::point(contextFor(scene, e), c);
        QVERIFY(item.has_value());
        QCOMPARE(item->space, AnnotationSpace::World);
        const auto& caps = item->geometry->capsules;
        QVERIFY(caps.size() > 2);   // two discs + the label strokes
        // first disc at the world position (entity translation applied), zero length, width = size
        QCOMPARE(caps[0].p0[0], 101.f);
        QCOMPARE(caps[0].p0[1], 2.f);
        QCOMPARE(caps[0].p1[0], caps[0].p0[0]);
        QCOMPARE(caps[0].widthPixels, c.sizePixels);
        QCOMPARE(caps[1].p0[0], 104.f);
        // label strokes are anchored at the marker and carry pixel offsets
        bool anyOffset = false;
        for (std::size_t i = 2; i < caps.size(); ++i)
            anyOffset |= caps[i].o0[0] != 0.f || caps[i].o1[0] != 0.f;
        QVERIFY(anyOffset);

        c.points.clear();
        QVERIFY(!annotation_extractors::point(contextFor(scene, e), c).has_value());   // empty: nothing to draw
    }

    void lineExtensionAndDash()
    {
        Scene scene;
        const Entity e = scene.createEntity("axis");
        LineViewComponent c;
        c.start = {0, 0, 0};
        c.end = {0, 0, 100};
        c.extendStartMm = 20;
        c.extendEndMm = 30;
        c.dashPixels = 12.f;
        const auto item = annotation_extractors::line(contextFor(scene, e), c);
        QVERIFY(item.has_value());
        const auto& cap = item->geometry->capsules.front();
        QCOMPARE(cap.p0[2], -20.f);
        QCOMPARE(cap.p1[2], 130.f);
        QCOMPARE(cap.dashPixels, 12.f);
    }

    void planeGeometry()
    {
        Scene scene;
        const Entity e = scene.createEntity("plane");
        PlaneViewComponent c;
        c.center = {0, 0, 10};
        c.normal = {0, 0, 1};
        c.up = {0, 1, 0};
        c.width = 40;
        c.height = 20;
        c.showNormal = false;
        const auto item = annotation_extractors::plane(contextFor(scene, e), c);
        QVERIFY(item.has_value());
        QCOMPARE(item->depth, DepthMode::Test);
        QCOMPARE(item->geometry->vertices.size(), std::size_t(6));   // fill quad
        QCOMPARE(item->geometry->capsules.size(), std::size_t(4));   // border
        float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
        for (const auto& v : item->geometry->vertices) {
            QCOMPARE(v.position[2], 10.f);
            minX = std::min(minX, v.position[0]); maxX = std::max(maxX, v.position[0]);
            minY = std::min(minY, v.position[1]); maxY = std::max(maxY, v.position[1]);
        }
        QCOMPARE(maxX - minX, 40.f);   // width along the in-plane x axis (up x normal = +x)
        QCOMPARE(maxY - minY, 20.f);
        c.normal = {0, 0, 0};
        QVERIFY(!annotation_extractors::plane(contextFor(scene, e), c).has_value());   // degenerate
    }

    void arrowGeometry()
    {
        Scene scene;
        const Entity e = scene.createEntity("arrow");
        ArrowViewComponent c;
        c.start = {0, 0, 0};
        c.end = {0, 0, 100};
        c.headLengthMm = 10;
        const auto item = annotation_extractors::arrow(contextFor(scene, e), c);
        QVERIFY(item.has_value());
        QCOMPARE(item->geometry->capsules.size(), std::size_t(1));
        QCOMPARE(item->geometry->capsules[0].p1[2], 90.f);          // the shaft stops where the head starts
        float maxZ = -1e9f;
        for (const auto& v : item->geometry->vertices)
            maxZ = std::max(maxZ, v.position[2]);
        QCOMPARE(maxZ, 100.f);                                       // the cone tip
        c.end = c.start;
        QVERIFY(!annotation_extractors::arrow(contextFor(scene, e), c).has_value());
    }

    void textPlacement()
    {
        Scene scene;
        const Entity e = scene.createEntity("label");
        TextViewComponent t;
        t.text = "Hi";
        t.position = {5, 6, 7};
        const auto world = annotation_extractors::text(contextFor(scene, e), t);
        QVERIFY(world.has_value());
        QCOMPARE(world->space, AnnotationSpace::World);
        QCOMPARE(world->geometry->capsules[0].p0[0], 5.f);

        t.screenSpace = true;
        t.corner = ViewCorner::BottomRight;
        const auto hud = annotation_extractors::text(contextFor(scene, e), t);
        QCOMPARE(hud->space, AnnotationSpace::Screen);
        QCOMPARE(hud->corner, ViewCorner::BottomRight);
        // right/bottom aligned: all glyph strokes lie left of and above the corner
        for (const auto& c : hud->geometry->capsules) {
            QVERIFY(c.o0[0] <= 0.f && c.o1[0] <= 0.f);
            QVERIFY(c.o0[1] <= 0.f);
        }
        t.text.clear();
        QVERIFY(!annotation_extractors::text(contextFor(scene, e), t).has_value());
    }

    void textHandlesDegreeAndNewlines()
    {
        Scene scene;
        const Entity e = scene.createEntity("label");
        TextViewComponent t;
        t.text = "45.0\xC2\xB0\nok";
        const auto item = annotation_extractors::text(contextFor(scene, e), t);
        QVERIFY(item.has_value());
        // two lines: the strokes span more than one line height (9 glyph pixels at 2 px)
        float minY = 1e9f, maxStroke = -1e9f;
        for (const auto& c : item->geometry->capsules) {
            minY = std::min(minY, c.o0[1]);
            maxStroke = std::max(maxStroke, c.o0[1]);
        }
        QVERIFY(maxStroke - minY > 18.f);
    }

    void pointCloudColours()
    {
        Scene scene;
        const Entity e = scene.createEntity("cloud");
        PointCloudViewComponent c;
        c.positions = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}};
        c.scalars = {0.f, 5.f, 10.f};
        c.colormap = Colormap::Grayscale;
        const auto item = annotation_extractors::pointCloud(contextFor(scene, e), c);
        QVERIFY(item.has_value());
        const auto& caps = item->geometry->capsules;
        QCOMPARE(caps.size(), std::size_t(3));
        QCOMPARE(int(caps[0].rgba[0]), 0);     // range from the data: 0 -> black, 10 -> white
        QCOMPARE(int(caps[1].rgba[0]), 128);
        QCOMPARE(int(caps[2].rgba[0]), 255);
        QCOMPARE(item->depth, DepthMode::Test);
        c.colors = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}};   // explicit colours win
        const auto item2 = annotation_extractors::pointCloud(contextFor(scene, e), c);
        QCOMPARE(int(item2->geometry->capsules[0].rgba[0]), 255);
        QCOMPARE(int(item2->geometry->capsules[0].rgba[1]), 0);
    }

    void scalarFieldColouring()
    {
        Scene scene;
        const Entity e = scene.createEntity("heat");
        auto mesh = std::make_shared<TriangleMesh>(primitives::makeBox({10, 10, 10}));
        ScalarFieldViewComponent c;
        c.mesh = mesh;
        c.scalars.assign(mesh->positions.size(), 0.f);
        for (std::size_t i = 0; i < c.scalars.size(); ++i)
            c.scalars[i] = float(i) / float(c.scalars.size() - 1);
        c.colormap = Colormap::Grayscale;
        c.scalars[3] = std::nanf("");
        const auto item = annotation_extractors::scalarField(contextFor(scene, e), c);
        QVERIFY(item.has_value());
        QVERIFY(item->opaqueSurface);
        QCOMPARE(item->geometry->vertices.size(), mesh->positions.size());
        QCOMPARE(item->geometry->indices.size(), mesh->indices.size());
        QCOMPARE(int(item->geometry->vertices[3].rgba[0]), 128);   // NaN: the grey nanColor
        QCOMPARE(int(item->geometry->vertices[0].rgba[0]), 0);
        QCOMPARE(int(item->geometry->vertices.back().rgba[0]), 255);
        QVERIFY(item->geometry->vertices[0].normal[0] != 0.f || item->geometry->vertices[0].normal[1] != 0.f ||
                item->geometry->vertices[0].normal[2] != 0.f);

        c.opacity = 0.5f;
        QVERIFY(!annotation_extractors::scalarField(contextFor(scene, e), c)->opaqueSurface);
        c.bands = 4;
        const auto banded = annotation_extractors::scalarField(contextFor(scene, e), c);
        std::set<int> levels;
        for (const auto& v : banded->geometry->vertices)
            levels.insert(v.rgba[0]);
        QVERIFY(levels.size() <= 5);   // four bands (+ the NaN vertex)

        // the legend is a separate screen-space item
        const auto legend = annotation_extractors::scalarFieldLegend(contextFor(scene, e), c);
        QVERIFY(legend.has_value());
        QCOMPARE(legend->space, AnnotationSpace::Screen);
        c.showLegend = false;
        QVERIFY(!annotation_extractors::scalarFieldLegend(contextFor(scene, e), c).has_value());
        c.scalars.pop_back();   // size mismatch: nothing to draw
        QVERIFY(!annotation_extractors::scalarField(contextFor(scene, e), c).has_value());
    }

    void gizmoAndMarkerSpaces()
    {
        Scene scene;
        const Entity e = scene.createEntity("g");
        TransformGizmoComponent g;
        g.position = {1, 2, 3};
        g.sizePixels = 120.f;
        const auto gi = annotation_extractors::gizmo(contextFor(scene, e), g);
        QVERIFY(gi.has_value());
        QCOMPARE(gi->space, AnnotationSpace::ScreenScaled);
        QCOMPARE(gi->anchor.z, 3.f);
        QCOMPARE(gi->pixelSize, 120.f);
        QVERIFY(!gi->geometry->vertices.empty());   // arrow heads and plane handles
        g.mode = GizmoMode::Rotate;
        QVERIFY(annotation_extractors::gizmo(contextFor(scene, e), g)->geometry->capsules.size() > 100);   // 3 rings

        OrientationMarkerComponent m;
        m.corner = ViewCorner::TopRight;
        const auto mi = annotation_extractors::orientationMarker(contextFor(scene, e), m);
        QCOMPARE(mi->space, AnnotationSpace::Corner);
        QCOMPARE(mi->corner, ViewCorner::TopRight);
        QCOMPARE(mi->pixelSize, m.sizePixels);
    }

    void crosshairBoundsAndGap()
    {
        Scene scene;
        const Entity e = scene.createEntity("x");
        CrosshairViewComponent c;
        c.position = {10, 20, 30};
        c.useBounds = true;
        c.boundsMin = {0, 0, 0};
        c.boundsMax = {100, 200, 300};
        c.showCenter = false;
        const auto item = annotation_extractors::crosshair(contextFor(scene, e), c);
        QCOMPARE(item->geometry->capsules.size(), std::size_t(3));
        const auto& x = item->geometry->capsules[0];
        QCOMPARE(x.p0[0], 0.f);
        QCOMPARE(x.p1[0], 100.f);
        QCOMPARE(x.p0[1], 20.f);
        c.gapMm = 5;
        QCOMPARE(annotation_extractors::crosshair(contextFor(scene, e), c)->geometry->capsules.size(), std::size_t(6));
        c.axes = 2;   // only y
        QCOMPARE(annotation_extractors::crosshair(contextFor(scene, e), c)->geometry->capsules.size(), std::size_t(2));
        c.axes = 7;
        c.gapMm = 0;
        c.showPlanes = true;
        const auto planes = annotation_extractors::crosshair(contextFor(scene, e), c);
        QCOMPARE(planes->geometry->vertices.size(), std::size_t(18));   // three quads
    }

    void incrementalExtractionSharesGeometry()
    {
        Scene scene;
        const Entity landmarks = scene.createEntity("landmarks");
        PointViewComponent pc;
        pc.add({0, 0, 0}, "A");
        scene.addComponent<PointViewComponent>(landmarks, pc);
        const Entity other = scene.createEntity("other");
        LineViewComponent lc;
        scene.addComponent<LineViewComponent>(other, lc);

        SceneExtractor extractor;
        extractor.registerExtractor<PointViewComponent, AnnotationItem>(annotation_extractors::point);
        extractor.registerExtractor<LineViewComponent, AnnotationItem>(annotation_extractors::line);
        ExtractionState state;
        auto s1 = extractor.extract(scene, state, scene.commit());
        QCOMPARE(s1->items<AnnotationItem>().size(), std::size_t(2));

        scene.patchComponent<LineViewComponent>(other, [](LineViewComponent& l) { l.end = {0, 0, 200}; });
        auto s2 = extractor.extract(scene, state, scene.commit());
        QCOMPARE(s2->items<AnnotationItem>().size(), std::size_t(2));
        QVERIFY(state.lastStats().incremental);
        std::uint64_t pointId1 = 0, pointId2 = 0, lineId1 = 0, lineId2 = 0;
        for (const auto& i : s1->items<AnnotationItem>())
            (i.entity == landmarks ? pointId1 : lineId1) = i.geometry->id;
        for (const auto& i : s2->items<AnnotationItem>())
            (i.entity == landmarks ? pointId2 : lineId2) = i.geometry->id;
        QCOMPARE(pointId2, pointId1);   // untouched: the same geometry (so the GPU buffers stay valid)
        QVERIFY(lineId2 != lineId1);    // edited: new geometry

        scene.setVisible(landmarks, false);
        auto s3 = extractor.extract(scene, state, scene.commit());
        QCOMPARE(s3->items<AnnotationItem>().size(), std::size_t(1));   // hidden entities are not drawn
    }

    void layerAndPriorityFromEntity()
    {
        Scene scene;
        const Entity e = scene.createEntity("p");
        scene.addComponent<RenderLayerComponent>(e, RenderLayerComponent{0x4u});
        RenderPropertiesComponent rp;
        rp.renderPriority = 7;
        scene.addComponent<RenderPropertiesComponent>(e, rp);
        PointViewComponent c;
        c.add({0, 0, 0});
        const auto item = annotation_extractors::point(contextFor(scene, e), c);
        QCOMPARE(item->layerMask, 0x4u);
        const auto plain = annotation_extractors::line(contextFor(scene, scene.createEntity("q")), LineViewComponent{});
        QCOMPARE(plain->priority, 100 + 10);        // lines sit below markers by default
        QCOMPARE(item->priority, 100 + 20 + 7);     // and RenderPropertiesComponent::renderPriority shifts them
    }

    void viewProjectorPerspective()
    {
        View v;
        // the centre pixel looks straight down -Z
        const Ray r = v.proj.ray(400, 300);
        QVERIFY(near(r.origin, {0, 0, 500}));
        QVERIFY(near(r.direction, {0, 0, -1}));
        // project / ray are inverse to each other
        for (const Vec3 p : {Vec3{0, 0, 0}, Vec3{50, -30, 20}, Vec3{-120, 80, -100}}) {
            const auto px = v.proj.project(p);
            QVERIFY(px.has_value());
            const Ray ray = v.proj.ray((*px)[0], (*px)[1]);
            const double t = dot(p - ray.origin, ray.direction);
            QVERIFY(near(ray.at(t), p, 1e-6));
        }
        // +Y is up on screen (smaller pixel y), +X right
        const auto a = *v.proj.project({0, 0, 0}), b = *v.proj.project({0, 50, 0}), c = *v.proj.project({50, 0, 0});
        QVERIFY(b[1] < a[1]);
        QVERIFY(c[0] > a[0]);
        // behind the camera
        QVERIFY(!v.proj.project({0, 0, 600}).has_value());
        // pixel size at a depth: 500 mm away, fov 45 deg, 600 px tall
        QVERIFY(std::abs(v.proj.worldUnitsPerPixel({0, 0, 0}) - 2.0 * 500.0 * std::tan(radians(22.5)) / 600.0) < 1e-9);
    }

    void viewProjectorOrthographic()
    {
        View v(true);
        QVERIFY(v.proj.isOrthographic());
        QCOMPARE(v.proj.worldUnitsPerPixel({0, 0, -999}), 0.5);   // 300 mm over 600 px, independent of depth
        const Ray r = v.proj.ray(500, 150);                       // 100 px right (50 mm * aspect...), 150 px up
        QVERIFY(near(r.direction, {0, 0, -1}));
        QVERIFY(std::abs(r.origin.x - 50.0) < 1e-9);
        QVERIFY(std::abs(r.origin.y - 75.0) < 1e-9);
        const auto px = *v.proj.project({50, 75, 0});
        QVERIFY(std::abs(px[0] - 500) < 1e-9 && std::abs(px[1] - 150) < 1e-9);
        QVERIFY(!View(true).proj.viewport().isEmpty());
        View empty;
        QVERIFY(!ViewProjector::fromCamera(empty.scene, empty.scene.createEntity("nocam"), Size(10, 10)).has_value());
        QVERIFY(!ViewProjector::fromCamera(empty.scene, empty.camera, Size(0, 10)).has_value());
    }

    void geometricHelpers()
    {
        const Ray line{{0, 0, 0}, {1, 0, 0}};
        const Ray ray{{3, 5, 0}, {0, -1, 0}};   // crosses the line's x = 3 from above
        const auto t = closestParamOnLine(line, ray);
        QVERIFY(t && std::abs(*t - 3.0) < 1e-12);
        QVERIFY(!closestParamOnLine(line, Ray{{0, 1, 0}, {1, 0, 0}}).has_value());   // parallel
        const auto hit = intersectRayPlane(Ray{{0, 0, 10}, {0, 0, -1}}, {0, 0, 2}, {0, 0, 1});
        QVERIFY(hit && near(*hit, {0, 0, 2}));
        QVERIFY(!intersectRayPlane(Ray{{0, 0, 10}, {0, 0, 1}}, {0, 0, 2}, {0, 0, 1}).has_value());   // behind
        QVERIFY(!intersectRayPlane(Ray{{0, 0, 10}, {1, 0, 0}}, {0, 0, 2}, {0, 0, 1}).has_value());   // parallel
        QCOMPARE(distancePointSegment2D(5, 5, {0, 0}, {10, 0}), 5.0);
        QCOMPARE(distancePointSegment2D(15, 0, {0, 0}, {10, 0}), 5.0);
    }

    void gizmoTranslateAxis()
    {
        View v;
        const Entity target = v.scene.createEntity("implant");
        TransformGizmo gizmo(v.scene, target);
        int changes = 0;
        gizmo.setChangedCallback([&](const Transform&) { ++changes; });

        // the X handle: a point 60% along the axis in screen space
        const double unit = v.proj.worldUnitsPerPixel({0, 0, 0}) * 110.0;
        const auto start = *v.proj.project({unit * 0.6, 0, 0});
        QCOMPARE(gizmo.pick(v.proj, start[0], start[1]), GizmoHandle::X);
        QCOMPARE(gizmo.hover(v.proj, start[0], start[1]), GizmoHandle::X);
        QCOMPARE(v.scene.tryGetComponent<TransformGizmoComponent>(gizmo.visual())->hovered, GizmoHandle::X);

        QVERIFY(gizmo.beginDrag(v.proj, start[0], start[1]));
        QVERIFY(gizmo.dragging());
        // drag 50 mm along +X in world: the mouse follows the projected point
        const auto end = *v.proj.project({unit * 0.6 + 50.0, 0, 0});
        QVERIFY(gizmo.drag(v.proj, end[0], end[1]));
        const Vec3 moved = v.scene.getLocalTransform(target).translation;
        QVERIFY(near(moved, {50, 0, 0}, 1e-6));
        // moving the mouse vertically does not leave the axis
        QVERIFY(gizmo.drag(v.proj, end[0], end[1] + 40));
        const Vec3 after = v.scene.getLocalTransform(target).translation;
        QVERIFY(std::abs(after.y) < 1e-9 && std::abs(after.z) < 1e-9);
        QVERIFY(changes >= 2);
        // the visual follows the target
        QVERIFY(near(v.scene.tryGetComponent<TransformGizmoComponent>(gizmo.visual())->position, after, 1e-9));
        gizmo.endDrag();
        QVERIFY(!gizmo.dragging());
        QCOMPARE(v.scene.tryGetComponent<TransformGizmoComponent>(gizmo.visual())->active, GizmoHandle::None);
    }

    void gizmoTranslateSnapsAndPlane()
    {
        View v;
        const Entity target = v.scene.createEntity("implant");
        TransformGizmo gizmo(v.scene, target);
        gizmo.setSnap(5.0, 0, 0);
        const double unit = v.proj.worldUnitsPerPixel({0, 0, 0}) * 110.0;

        // XY plane handle (normal Z): the square 0.25..0.55 along X and Y
        const auto p0 = *v.proj.project({unit * 0.4, unit * 0.4, 0});
        QCOMPARE(gizmo.pick(v.proj, p0[0], p0[1]), GizmoHandle::XY);
        QVERIFY(gizmo.beginDrag(v.proj, p0[0], p0[1]));
        const auto p1 = *v.proj.project({unit * 0.4 + 22.0, unit * 0.4 - 13.0, 0});
        QVERIFY(gizmo.drag(v.proj, p1[0], p1[1]));
        const Vec3 t = v.scene.getLocalTransform(target).translation;
        QVERIFY(near(t, {20, -15, 0}, 1e-6));   // snapped to 5 mm in both in-plane directions
        gizmo.endDrag();
    }

    void gizmoCentreMovesInViewPlane()
    {
        View v;
        const Entity target = v.scene.createEntity("implant");
        v.scene.setLocalTransform(target, Transform::fromTranslation({0, 0, 40}));
        TransformGizmo gizmo(v.scene, target);
        const auto c = *v.proj.project({0, 0, 40});
        QCOMPARE(gizmo.pick(v.proj, c[0], c[1]), GizmoHandle::Center);
        QVERIFY(gizmo.beginDrag(v.proj, c[0], c[1]));
        const auto to = *v.proj.project({30, -20, 40});
        QVERIFY(gizmo.drag(v.proj, to[0], to[1]));
        QVERIFY(near(v.scene.getLocalTransform(target).translation, {30, -20, 40}, 1e-6));   // depth is kept
    }

    void gizmoRotate()
    {
        View v;
        const Entity target = v.scene.createEntity("implant");
        TransformGizmo gizmo(v.scene, target);
        gizmo.setMode(GizmoMode::Rotate);
        const double unit = v.proj.worldUnitsPerPixel({0, 0, 0}) * 110.0;
        // the Z ring lies in the XY plane (facing the camera): grab it on its +X side
        const auto grab = *v.proj.project({unit * 0.85, 0, 0});
        const GizmoHandle h = gizmo.pick(v.proj, grab[0], grab[1]);
        QVERIFY(h == GizmoHandle::Z || h == GizmoHandle::Y);   // the Y ring is edge-on and also passes through here
        // drag from the +X point of the ring to its +Y point: a 90 degree turn about Z
        const auto top = *v.proj.project({0, unit * 0.85, 0});
        // pick the Z handle explicitly by starting exactly on the ring away from the Y ring's edge-on line
        const auto start = *v.proj.project({unit * 0.85 * std::cos(radians(30)), unit * 0.85 * std::sin(radians(30)), 0});
        QCOMPARE(gizmo.pick(v.proj, start[0], start[1]), GizmoHandle::Z);
        QVERIFY(gizmo.beginDrag(v.proj, start[0], start[1]));
        const auto end = *v.proj.project({unit * 0.85 * std::cos(radians(120)), unit * 0.85 * std::sin(radians(120)), 0});
        QVERIFY(gizmo.drag(v.proj, end[0], end[1]));
        const Quat q = v.scene.getLocalTransform(target).rotation;
        const Vec3 x = rotate(q, {1, 0, 0});
        QVERIFY(near(x, {0, 1, 0}, 1e-3));   // +X now points along +Y (90 degrees about +Z)
        // the position is untouched
        QVERIFY(near(v.scene.getLocalTransform(target).translation, {0, 0, 0}));
        (void)top;
        gizmo.endDrag();
    }

    void gizmoRotateSnap()
    {
        View v;
        const Entity target = v.scene.createEntity("implant");
        TransformGizmo gizmo(v.scene, target);
        gizmo.setMode(GizmoMode::Rotate);
        gizmo.setSnap(0, 15.0, 0);
        const double unit = v.proj.worldUnitsPerPixel({0, 0, 0}) * 110.0;
        auto ringPoint = [&](double deg) {
            return *v.proj.project({unit * 0.85 * std::cos(radians(deg)), unit * 0.85 * std::sin(radians(deg)), 0});
        };
        const auto s = ringPoint(30);
        QVERIFY(gizmo.beginDrag(v.proj, s[0], s[1]));
        const auto e = ringPoint(30 + 40);   // 40 degrees snaps to 45
        QVERIFY(gizmo.drag(v.proj, e[0], e[1]));
        const Vec3 x = rotate(v.scene.getLocalTransform(target).rotation, {1, 0, 0});
        QVERIFY(std::abs(degrees(std::atan2(x.y, x.x)) - 45.0) < 1e-3);
    }

    void gizmoScale()
    {
        View v;
        const Entity target = v.scene.createEntity("implant");
        TransformGizmo gizmo(v.scene, target);
        gizmo.setMode(GizmoMode::Scale);
        const double unit = v.proj.worldUnitsPerPixel({0, 0, 0}) * 110.0;
        const auto start = *v.proj.project({unit * 0.5, 0, 0});
        QCOMPARE(gizmo.pick(v.proj, start[0], start[1]), GizmoHandle::X);
        QVERIFY(gizmo.beginDrag(v.proj, start[0], start[1]));
        const auto end = *v.proj.project({unit * 1.0, 0, 0});   // twice as far from the centre
        QVERIFY(gizmo.drag(v.proj, end[0], end[1]));
        const Vec3 s = v.scene.getLocalTransform(target).scale;
        QVERIFY(std::abs(s.x - 2.0) < 1e-6);
        QCOMPARE(s.y, 1.0);
        QCOMPARE(s.z, 1.0);
        gizmo.endDrag();

        // uniform scale from the centre handle
        const auto c = *v.proj.project({0, 0, 0});
        QCOMPARE(gizmo.pick(v.proj, c[0] + 1, c[1]), GizmoHandle::Center);
    }

    void gizmoHierarchyAndMissing()
    {
        View v;
        const Entity parent = v.scene.createEntity("bone");
        v.scene.setLocalTransform(parent, Transform::fromTranslation({100, 0, 0}));
        const Entity target = v.scene.createEntity("implant", parent);
        TransformGizmo gizmo(v.scene, target);
        // the gizmo sits at the target's world position
        QVERIFY(near(v.scene.tryGetComponent<TransformGizmoComponent>(gizmo.visual())->position, {100, 0, 0}));
        const double unit = v.proj.worldUnitsPerPixel({100, 0, 0}) * 110.0;
        const auto start = *v.proj.project({100 + unit * 0.6, 0, 0});
        QVERIFY(gizmo.beginDrag(v.proj, start[0], start[1]));
        const auto end = *v.proj.project({100 + unit * 0.6 + 20, 0, 0});
        QVERIFY(gizmo.drag(v.proj, end[0], end[1]));
        // the local translation is expressed in the parent's frame: +20 mm, not 120
        QVERIFY(near(v.scene.getLocalTransform(target).translation, {20, 0, 0}, 1e-6));
        gizmo.endDrag();

        QCOMPARE(gizmo.pick(v.proj, 5, 5), GizmoHandle::None);          // far from every handle
        QVERIFY(!gizmo.beginDrag(v.proj, 5, 5));
        QVERIFY(!gizmo.drag(v.proj, 5, 5));                              // not dragging
        gizmo.setVisible(false);
        const auto onHandle = *v.proj.project({100 + unit * 0.6 + 20, 0, 0});
        QCOMPARE(gizmo.pick(v.proj, onHandle[0], onHandle[1]), GizmoHandle::None);   // hidden gizmo takes no clicks

        const Entity visual = gizmo.visual();
        {
            TransformGizmo temp(v.scene, target);
            QVERIFY(v.scene.isValid(temp.visual()));
        }
        QVERIFY(v.scene.isValid(visual));
    }

    void gizmoDestroyRemovesVisual()
    {
        Scene scene;
        const Entity target = scene.createEntity("t");
        Entity visual;
        {
            TransformGizmo g(scene, target);
            visual = g.visual();
            QVERIFY(scene.isValid(visual));
        }
        QVERIFY(!scene.isValid(visual));
    }

    void crosshairSync()
    {
        Scene scene;
        const Entity e = scene.createEntity("cross");
        scene.addComponent<CrosshairViewComponent>(e, CrosshairViewComponent{});
        CrosshairSync sync;
        sync.setBounds({0, 0, 0}, {100, 100, 100});
        std::vector<Vec3> seenA, seenB;
        const int a = sync.connect([&](const Vec3& p) { seenA.push_back(p); });
        const int b = sync.connect([&](const Vec3& p) { seenB.push_back(p); });
        sync.connectEntity(scene, e);

        sync.setPosition({10, 20, 30}, a);   // `a` moved it: it is not told
        QCOMPARE(seenA.size(), std::size_t(0));
        QCOMPARE(seenB.size(), std::size_t(1));
        QVERIFY(near(scene.tryGetComponent<CrosshairViewComponent>(e)->position, {10, 20, 30}));
        sync.setPosition({500, -5, 50});     // clamped into the box
        QVERIFY(near(sync.position(), {100, 0, 50}));
        QVERIFY(near(seenA.back(), {100, 0, 50}));
        sync.disconnect(b);
        sync.setPosition({1, 2, 3});
        QCOMPARE(seenB.size(), std::size_t(2));   // no longer notified
        sync.clearBounds();
        sync.setPosition({500, 500, 500});
        QVERIFY(near(sync.position(), {500, 500, 500}));
    }

    void crosshairSyncReentrancy()
    {
        CrosshairSync sync;
        int calls = 0;
        int self = -1;
        self = sync.connect([&](const Vec3&) {
            ++calls;
            sync.disconnect(self);   // a listener may remove itself while being notified
        });
        sync.setPosition({1, 1, 1});
        sync.setPosition({2, 2, 2});
        QCOMPARE(calls, 1);
    }

    void surfaceDistanceOfSpheres()
    {
        const TriangleMesh reference = primitives::makeSphere(20.0, 48, 24);
        TriangleMesh probe = primitives::makeSphere(25.0, 24, 12);
        const auto d = surfaceDistances(probe, reference);
        QCOMPARE(d.size(), probe.positions.size());
        for (const float x : d)
            QVERIFY2(std::abs(x - 5.f) < 0.3f, "an outer sphere of radius 25 is about 5 mm from the radius-20 surface");
        // points inside are negative when signed
        const std::vector<Vec3f> pts = {{0, 0, 0}, {30, 0, 0}, {10, 0, 0}};
        SurfaceDistanceOptions signedOpt;
        signedOpt.signedDistance = true;
        const auto s = surfaceDistances(pts, reference, signedOpt);
        QVERIFY(std::abs(s[0] + 20.f) < 0.5f);
        QVERIFY(std::abs(s[1] - 10.f) < 0.5f);
        QVERIFY(std::abs(s[2] + 10.f) < 0.5f);
        const auto u = surfaceDistances(pts, reference);
        QVERIFY(u[0] > 0 && u[2] > 0);   // unsigned
        QVERIFY(surfaceDistances(pts, TriangleMesh{})[0] != surfaceDistances(pts, TriangleMesh{})[0]);   // NaN: no surface
    }

    void surfaceDistanceMatchesBruteForceAndParallelPath()
    {
        // enough points to take the multi-threaded path
        const TriangleMesh reference = primitives::makeBox({40, 30, 20});
        std::vector<Vec3f> pts;
        for (int i = 0; i < 5000; ++i)
            pts.push_back({float((i * 37) % 101) - 50.f, float((i * 53) % 97) - 48.f, float((i * 71) % 89) - 44.f});
        const auto d = surfaceDistances(pts, reference);
        for (std::size_t i = 0; i < pts.size(); i += 97) {
            // distance to an axis-aligned box: outside by the clamped overshoot, inside by the nearest face
            const double dx = std::max(std::abs(pts[i].x) - 20.0, 0.0), dy = std::max(std::abs(pts[i].y) - 15.0, 0.0),
                         dz = std::max(std::abs(pts[i].z) - 10.0, 0.0);
            const double outside = std::sqrt(dx * dx + dy * dy + dz * dz);
            const double expected = outside > 0 ? outside
                                                : std::min({20.0 - std::abs(pts[i].x), 15.0 - std::abs(pts[i].y), 10.0 - std::abs(pts[i].z)});
            QVERIFY2(std::abs(d[i] - expected) < 1e-3, qPrintable(QString::number(i)));
        }
    }
};

QTEST_APPLESS_MAIN(AnnotationCpuTests)
#include "tst_annotation_cpu.moc"
