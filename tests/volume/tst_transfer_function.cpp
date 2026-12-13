// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtTest>

#include <mvx/volume/VolumeComponent.hpp>

using namespace mvx;

class TstTransferFunction : public QObject {
    Q_OBJECT
private slots:
    void bakesPiecewiseLinearRamps()
    {
        const auto lut = TransferFunction::grayscale().bake();
        QCOMPARE(int(lut[0][0]), 0);
        QCOMPARE(int(lut[0][3]), 0);
        QCOMPARE(int(lut[255][0]), 255);
        QCOMPARE(int(lut[255][3]), 255);
        QVERIFY(std::abs(int(lut[128][0]) - 128) <= 1);
        // clamps outside the first/last point
        TransferFunction tf({{0.25, {1, 0, 0, 1}}, {0.75, {0, 0, 1, 1}}});
        const auto b = tf.bake();
        QCOMPARE(int(b[0][0]), 255);   // red before the first point
        QCOMPARE(int(b[255][2]), 255); // blue after the last
        QVERIFY(std::abs(int(b[128][0]) - 128) <= 3 && std::abs(int(b[128][2]) - 127) <= 3); // halfway
    }

    void validationRejectsBadPoints()
    {
        QVERIFY(TransferFunction::grayscale().validate().ok());
        QVERIFY(TransferFunction::heat().validate().ok());
        QVERIFY(!TransferFunction().validate().ok());
        QVERIFY(!TransferFunction({{0.5, {1, 1, 1, 1}}, {0.5, {0, 0, 0, 0}}}).validate().ok());  // not increasing
        QVERIFY(!TransferFunction({{-0.1, {1, 1, 1, 1}}}).validate().ok());
        QVERIFY(!TransferFunction({{0.0, {2, 1, 1, 1}}}).validate().ok());
        // an invalid function still bakes (to grayscale) rather than producing garbage
        QCOMPARE(int(TransferFunction().bake()[255][0]), 255);
    }

    void slicePlaneFollowsVoxelAxes()
    {
        VolumeGeometry g;
        g.dims = {11, 21, 31};
        g.spacing = {1, 2, 3};
        g.origin = {5, 6, 7};
        const SlicePlane k = SlicePlane::alongVoxelAxis(g, 2, 0.5);
        QCOMPARE(k.normal.z, 1.0);
        QCOMPARE(k.point.z, 7.0 + 15 * 3.0);
        QCOMPARE(k.point.x, 5.0 + 5 * 1.0); // the in-plane position is the volume centre
        const SlicePlane i0 = SlicePlane::alongVoxelAxis(g, 0, 0.0);
        QCOMPARE(i0.normal.x, 1.0);
        QCOMPARE(i0.point.x, 5.0);
    }
};

QTEST_GUILESS_MAIN(TstTransferFunction)
#include "tst_transfer_function.moc"
