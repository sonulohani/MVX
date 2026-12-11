// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtTest>

#include <cmath>

#include <mvx/qtquick/MeshView.hpp>
#include <mvx/qtquick/OrbitCameraController.hpp>
#include <mvx/qtquick/Session.hpp>

using namespace mvx;
using namespace mvx::qtquick;

namespace {
Vec3 cameraPosition(Session& s)
{
    s.scene().updateTransforms();
    const Mat4& w = s.scene().getComponent<TransformComponent>(s.camera()).world;
    return {w.at(0, 3), w.at(1, 3), w.at(2, 3)};
}
Vec3 cameraForward(Session& s) // -Z of the camera
{
    const Mat4& w = s.scene().getComponent<TransformComponent>(s.camera()).world;
    return {-w.at(0, 2), -w.at(1, 2), -w.at(2, 2)};
}
} // namespace

class TstSession : public QObject {
    Q_OBJECT
private slots:
    void cameraLooksAtTargetFromEye()
    {
        Session s;
        auto* o = s.orbit();
        o->setTarget({10, 20, 30});
        o->setAzimuth(30);
        o->setElevation(40);
        o->setDistance(250);
        const Vec3 pos = cameraPosition(s);
        const QVector3D eye = o->eye();
        QVERIFY(std::abs(pos.x - eye.x()) < 1e-3 && std::abs(pos.y - eye.y()) < 1e-3 && std::abs(pos.z - eye.z()) < 1e-3);
        QVERIFY(std::abs(length(pos - Vec3{10, 20, 30}) - 250.0) < 1e-3);
        const Vec3 toTarget = normalized(Vec3{10, 20, 30} - pos);
        const Vec3 fwd = cameraForward(s);
        QVERIFY(dot(toTarget, fwd) > 0.99999);
    }

    void inputIsClampedAndNotifies()
    {
        Session s;
        QSignalSpy spy(&s, &Session::changed);
        auto* o = s.orbit();
        o->orbitBy(0, 100000);
        QCOMPARE(o->elevation(), OrbitCameraController::kMaxElevation);
        o->orbitBy(0, -1000000);
        QCOMPARE(o->elevation(), -OrbitCameraController::kMaxElevation);
        o->setDistance(-5);
        QCOMPARE(o->distance(), OrbitCameraController::kMinDistance);
        o->setDistance(100);
        o->zoomBy(0.5);
        QCOMPARE(o->distance(), 50.0);
        o->zoomBy(-1); // ignored
        QCOMPARE(o->distance(), 50.0);
        QVERIFY(spy.count() >= 4);
        const double az = o->azimuth();
        o->orbitBy(10, 0);
        QVERIFY(o->azimuth() < az); // dragging right turns the scene right
        QVERIFY(std::abs(o->azimuth()) <= 180.0);
    }

    void panMovesTargetInViewPlane()
    {
        Session s;
        auto* o = s.orbit();
        o->setTarget({});
        o->setAzimuth(0);
        o->setElevation(0);
        o->setDistance(100);
        const QVector3D before = o->target();
        o->panBy(50, 0, 500);
        const QVector3D delta = o->target() - before;
        // Camera looks along -X, so the view plane is Y/Z; dragging right moves the target -Y... never along the view axis.
        QVERIFY(std::abs(delta.x()) < 1e-4f);
        QVERIFY(delta.length() > 1.0f);
        o->panBy(0, 0, 0); // zero-height viewport is ignored
    }

    void frameFitsSphere()
    {
        Session s;
        s.orbit()->frame({1, 2, 3}, 50);
        QCOMPARE(s.orbit()->target(), QVector3D(1, 2, 3));
        const double fov = s.cameraComponent().fovY;
        QVERIFY(s.orbit()->distance() * std::sin(fov * 0.5) >= 50.0);
    }

    void meshViewOwnsItsEntity()
    {
        Session s;
        MeshView mv;
        QSignalSpy spy(&s, &Session::changed);
        mv.setShape(MeshView::Shape::Sphere); // before attaching: no scene effect
        QVERIFY(mv.entity().isNull());
        mv.setSession(&s);
        const Entity e = mv.entity();
        QVERIFY(s.scene().isValid(e));
        QVERIFY(s.scene().hasComponent<MeshComponent>(e));
        QCOMPARE(s.meshLibrary()->size(), size_t(1));

        const MeshHandle first = s.scene().getComponent<MeshComponent>(e).mesh;
        mv.setSize({20, 20, 20});
        const MeshHandle second = s.scene().getComponent<MeshComponent>(e).mesh;
        QVERIFY(!(first == second));
        QCOMPARE(s.meshLibrary()->size(), size_t(1)); // the old mesh is released

        mv.setColor(Qt::red);
        mv.setOpacity(0.5);
        QCOMPARE(s.scene().getComponent<MaterialComponent>(e).baseColor.x, 1.0f);
        QCOMPARE(s.scene().getComponent<RenderPropertiesComponent>(e).opacity, 0.5f);
        mv.setVisible(false);
        QVERIFY(!s.scene().isVisible(e));
        mv.setPosition({5, 6, 7});
        s.scene().updateTransforms();
        QCOMPARE(s.scene().getComponent<TransformComponent>(e).world.at(2, 3), 7.0);
        QVERIFY(spy.count() >= 5);

        mv.setSession(nullptr);
        QVERIFY(!s.scene().isValid(e));
        QCOMPARE(s.meshLibrary()->size(), size_t(0));
    }

    void meshViewSurvivesSessionDestruction()
    {
        auto* s = new Session;
        MeshView mv;
        mv.setSession(s);
        delete s; // QPointer clears; the view must not touch the dead session
        mv.setColor(Qt::blue);
        mv.setSession(nullptr);
    }
};

QTEST_MAIN(TstSession)
#include "tst_session.moc"
