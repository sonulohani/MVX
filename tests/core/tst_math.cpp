// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtTest>

#include <mvx/core/Math.hpp>

using namespace mvx;

class TstMath : public QObject {
    Q_OBJECT
private slots:
    void columnMajorLayout()
    {
        const Mat4 t = translation({1, 2, 3});
        QCOMPARE(t.m[12], 1.0);
        QCOMPARE(t.m[13], 2.0);
        QCOMPARE(t.m[14], 3.0);
        QCOMPARE(t.at(0, 3), 1.0);
    }
    void multiplicationOrder()
    {
        // (T * S) p : scale first, then translate.
        const Mat4 m = translation({10, 0, 0}) * scaling({2, 2, 2});
        const Vec3 p = transformPoint(m, {1, 0, 0});
        QCOMPARE(p.x, 12.0);
    }
    void quaternionRotatesCounterClockwise()
    {
        const Quat q = quatFromAxisAngle({0, 0, 1}, radians(90));
        const Vec3 v = rotate(q, {1, 0, 0});
        QVERIFY(std::abs(v.x) < 1e-12);
        QVERIFY(std::abs(v.y - 1.0) < 1e-12);
        const Vec3 w = transformPoint(rotation(q), {1, 0, 0});
        QVERIFY(std::abs(w.y - 1.0) < 1e-12);
    }
    void quaternionProductAppliesRightFirst()
    {
        const Quat a = quatFromAxisAngle({0, 0, 1}, radians(90));
        const Quat b = quatFromAxisAngle({1, 0, 0}, radians(90));
        const Vec3 viaQuat = rotate(a * b, {0, 1, 0});
        const Vec3 viaMat = transformPoint(rotation(a) * rotation(b), {0, 1, 0});
        QVERIFY(std::abs(viaQuat.x - viaMat.x) < 1e-12);
        QVERIFY(std::abs(viaQuat.y - viaMat.y) < 1e-12);
        QVERIFY(std::abs(viaQuat.z - viaMat.z) < 1e-12);
    }
    void inverseRoundTrip()
    {
        Transform t;
        t.translation = {3, -4, 5};
        t.rotation = normalized(Quat{0.9, 0.1, -0.3, 0.2});
        t.scale = {2, 3, 0.5};
        const Mat4 m = t.toMatrix();
        const auto inv = inverse(m);
        QVERIFY(inv.has_value());
        QVERIFY(nearlyEqual(m * *inv, Mat4{}, 1e-12));
    }
    void singularInverseFails()
    {
        QVERIFY(!inverse(scaling({1, 0, 1})).has_value());
    }
    void decomposeRoundTrip()
    {
        Transform t;
        t.translation = {1, 2, 3};
        t.rotation = quatFromAxisAngle({1, 1, 0}, radians(37));
        t.scale = {2, 3, 4};
        const auto d = decompose(t.toMatrix());
        QVERIFY(d.has_value());
        QVERIFY(nearlyEqual(d->toMatrix(), t.toMatrix(), 1e-9));
    }
    void decomposeRejectsShear()
    {
        Mat4 m;
        m.at(0, 1) = 0.5; // shear
        QVERIFY(!decompose(m).has_value());
    }
    void decomposeReflection()
    {
        const Mat4 m = scaling({-1, 1, 1});
        const auto d = decompose(m);
        QVERIFY(d.has_value());
        QVERIFY(nearlyEqual(d->toMatrix(), m, 1e-12));
    }
    void lookAtLooksDownMinusZ()
    {
        const Mat4 v = lookAt({0, 0, 5}, {0, 0, 0}, {0, 1, 0});
        const Vec3 p = transformPoint(v, {0, 0, 0});
        QVERIFY(std::abs(p.z + 5.0) < 1e-12); // in front of camera => negative z
    }
    void perspectiveMapsNearFarToGlRange()
    {
        const Mat4 p = perspective(radians(60), 1.0, 1.0, 10.0);
        const Vec4 n = p * Vec4{0, 0, -1, 1};
        const Vec4 f = p * Vec4{0, 0, -10, 1};
        QVERIFY(std::abs(n.z / n.w + 1.0) < 1e-12);
        QVERIFY(std::abs(f.z / f.w - 1.0) < 1e-12);
    }
    void floatConversionIsExplicitAndColumnMajor()
    {
        const Mat4f f = toFloat(translation({1, 2, 3}));
        QCOMPARE(f.m[12], 1.0f);
        QCOMPARE(f.m[14], 3.0f);
    }
    void doublePrecisionKeepsLargeCoordinates()
    {
        // 1e7 mm + 0.001 mm is representable in double but not in float.
        const Mat4 m = translation({1e7, 0, 0}) * translation({0.001, 0, 0});
        QVERIFY(std::abs(m.at(0, 3) - 10000000.001) < 1e-6);
        QVERIFY(static_cast<float>(10000000.001) == static_cast<float>(10000000.0));
    }
};

QTEST_APPLESS_MAIN(TstMath)
#include "tst_math.moc"
