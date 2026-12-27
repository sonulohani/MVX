// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Annotation and gizmo picking: sub-element ids, screen-space tolerance and the priority policy.

#include <QtTest>

#include <PickTestRig.hpp>

#include <mvx/annotation/Annotation.hpp>

using namespace mvx;
using namespace mvx::test;

namespace {

auto annotations()
{
    return [](EngineBuilder& b) { addAnnotations(b); };
}

template<class C>
Entity add(PickRig& rig, const C& component)
{
    const Entity e = rig.scene.createEntity("annotation");
    rig.scene.addComponent<C>(e, component);
    return e;
}

bool is(const std::vector<PickHit>& hits, Entity e, AnnotationPart part, std::uint32_t element)
{
    if (hits.empty() || hits[0].entity != e || hits[0].surface != PickSurface::Annotation)
        return false;
    const auto* d = hits[0].as<AnnotationPickDetail>();
    return d && d->part == part && d->element == element;
}

} // namespace

class TstAnnotationPicking final : public QObject {
    Q_OBJECT
private slots:
    void pointsReportTheirIndexWithinTheTolerance()
    {
        MVX_RIG_OR_SKIP(rig, annotations());
        PointViewComponent c;
        c.points = {{{-40, 0, 0}, {}, {}}, {{40, 0, 5}, {}, {}}};
        c.showLabels = false;
        const Entity e = add(rig, c);
        auto hits = rig.pick(PickRig::pixelAt(40, 0));
        QVERIFY(is(hits, e, AnnotationPart::Point, 1));
        QVERIFY(close(hits[0].position, {40, 0, 5}));
        QCOMPARE(hits[0].screenDistance, 0.0f);
        // 8 px from the centre: 1.5 px of halo and 5 of marker are covered, the rest is tolerance
        const Point beside = PickRig::pixelAt(-31, 0);
        QVERIFY(is(rig.pick(beside), e, AnnotationPart::Point, 0));
        PickOptions o = rig.options(beside);
        o.query.annotationTolerancePixels = 0;
        QVERIFY(rig.pick(o).empty());
        QVERIFY(rig.pick(PickRig::pixelAt(0, 0)).empty());
        // not part of the default (surface) picking
        PickOptions legacy;
        legacy.viewport = Size(kViewSize, kViewSize);
        legacy.pixel = PickRig::pixelAt(40, 0);
        auto old = rig.engine->pickPoint(rig.engine->extract(rig.scene), rig.camera, legacy);
        QVERIFY(old && !old.value());
        MVX_VERIFY_CLEAN(rig);
    }

    void polylinesReportSegmentsAndVertices()
    {
        MVX_RIG_OR_SKIP(rig, annotations());
        PolylineViewComponent c;
        c.points = {{-50, -50, 0}, {-50, 50, 0}, {50, 50, 20}, {50, -50, 0}};
        c.showVertices = true;
        const Entity e = add(rig, c);
        QVERIFY(is(rig.pick(PickRig::pixelAt(-50, 10)), e, AnnotationPart::Segment, 0));
        const auto top = rig.pick(PickRig::pixelAt(10, 50));
        QVERIFY(is(top, e, AnnotationPart::Segment, 1));
        QVERIFY(std::abs(top[0].position.z - 20 * (top[0].position.x + 50) / 100) < 0.5);
        QVERIFY(is(rig.pick(PickRig::pixelAt(50, 0)), e, AnnotationPart::Segment, 2));
        QVERIFY(is(rig.pick(PickRig::pixelAt(50, 50)), e, AnnotationPart::Point, 2));
        MVX_VERIFY_CLEAN(rig);
    }

    void planesCloudsAndMeasurements()
    {
        MVX_RIG_OR_SKIP(rig, annotations());
        PlaneViewComponent plane;
        plane.center = {-50, 40, 10};
        plane.width = plane.height = 40;
        plane.showNormal = false;
        const Entity p = add(rig, plane);
        const auto surface = rig.pick(PickRig::pixelAt(-45, 45));
        QVERIFY(is(surface, p, AnnotationPart::Surface, 0));
        QVERIFY(std::abs(surface[0].position.z - 10) < 1e-3);
        QVERIFY(is(rig.pick(PickRig::pixelAt(-30, 40)), p, AnnotationPart::Segment, 1)); // right border

        PointCloudViewComponent cloud;
        for (int i = 0; i < 20000; ++i)
            cloud.add({20 + (i % 200) * 0.3, -60 + (i / 200) * 0.3, 0});
        cloud.add({60, 60, 0}); // element 20000
        cloud.sizePixels = 2;
        const Entity pc = add(rig, cloud);
        QVERIFY(is(rig.pick(PickRig::pixelAt(60, 60)), pc, AnnotationPart::Point, 20000));

        MeasurementViewComponent m;
        m.points = {{-60, -40, 0}, {-20, -40, 0}};
        m.showLabel = false;
        const Entity me = add(rig, m);
        QVERIFY(is(rig.pick(PickRig::pixelAt(-40, -40)), me, AnnotationPart::Segment, 0));
        QVERIFY(is(rig.pick(PickRig::pixelAt(-20, -40)), me, AnnotationPart::Point, 1));
        MVX_VERIFY_CLEAN(rig);
    }

    void overlaysGizmosAndDepthTestedAnnotations()
    {
        MVX_RIG_OR_SKIP(rig, annotations());
        const Entity mesh = rig.addMesh(quad(60), Transform::fromTranslation({0, 0, 50}));

        LineViewComponent hidden;
        hidden.start = {-30, -20, 0};
        hidden.end = {30, -20, 0};
        hidden.depth = DepthMode::Test;
        add(rig, hidden);
        QCOMPARE(rig.pick(PickRig::pixelAt(0, -20)).at(0).entity, mesh); // behind the quad

        LineViewComponent onTop = hidden;
        onTop.start.y = onTop.end.y = -40;
        onTop.depth = DepthMode::OnTop;
        const Entity line = add(rig, onTop);
        const auto both = rig.pick(PickRig::pixelAt(0, -40), 4);
        QCOMPARE(both.size(), std::size_t(2));
        QCOMPARE(both[0].entity, line);
        QCOMPARE(both[0].layer, PickPriority::Overlay);
        QCOMPARE(both[1].entity, mesh);

        TransformGizmoComponent gizmo;
        gizmo.position = {0, 0, 0};
        gizmo.sizePixels = 60;
        const Entity g = add(rig, gizmo);
        const auto x = rig.pick(PickRig::pixelAt(40, 0));
        QVERIFY(is(x, g, AnnotationPart::GizmoHandle, std::uint32_t(GizmoHandle::X)));
        QCOMPARE(x[0].layer, PickPriority::Gizmo);
        QVERIFY(is(rig.pick(PickRig::pixelAt(0, 40)), g, AnnotationPart::GizmoHandle, std::uint32_t(GizmoHandle::Y)));
        QVERIFY(is(rig.pick(PickRig::pixelAt(24, 24)), g, AnnotationPart::GizmoHandle, std::uint32_t(GizmoHandle::XY)));
        QVERIFY(is(rig.pick(PickRig::pixelAt(0, 0)), g, AnnotationPart::GizmoHandle,
                   std::uint32_t(GizmoHandle::Center)));
        MVX_VERIFY_CLEAN(rig);
    }

    void screenSpaceText()
    {
        MVX_RIG_OR_SKIP(rig, annotations());
        TextViewComponent c;
        c.text = "HUD";
        c.screenSpace = true;
        c.corner = ViewCorner::TopLeft;
        c.marginPixels = 8;
        c.background = {0, 0, 0, 1};
        const Entity e = add(rig, c);
        const auto hits = rig.pick(Point(18, 16));
        QVERIFY(is(hits, e, AnnotationPart::Stroke, 0));
        QVERIFY(rig.pick(Point(180, 180)).empty());
        MVX_VERIFY_CLEAN(rig);
    }
};

QTEST_GUILESS_MAIN(TstAnnotationPicking)
#include "tst_annotation_picking.moc"
