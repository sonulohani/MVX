// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtTest>

#include <mvx/imaging/Phantom.hpp>
#include <mvx/medical/Measurements.hpp>

using namespace mvx;

class TstMedical : public QObject {
    Q_OBJECT
private slots:
    void geometricMeasurements()
    {
        QCOMPARE(distanceMm({0, 0, 0}, {3, 4, 12}), 13.0);
        QVERIFY(std::abs(angleDegrees({1, 0, 0}, {0, 0, 0}, {0, 1, 0}) - 90.0) < 1e-9);
        QVERIFY(std::abs(angleDegrees({1, 0, 0}, {0, 0, 0}, {-1, 0, 0}) - 180.0) < 1e-9);
        QVERIFY(std::abs(angleDegrees({1, 0, 0}, {0, 0, 0}, {1, 1, 0}) - 45.0) < 1e-9);
        QCOMPARE(angleDegrees({0, 0, 0}, {0, 0, 0}, {1, 0, 0}), 0.0); // degenerate arm
        const Vec3 path[] = {{0, 0, 0}, {3, 4, 0}, {3, 4, 5}};
        QCOMPARE(polylineLengthMm(path), 10.0);
        QCOMPARE(polylineLengthMm({}), 0.0);
        const Vec3 square[] = {{0, 0, 1}, {4, 0, 1}, {4, 3, 1}, {0, 3, 1}};
        QCOMPARE(polygonAreaMm2(square), 12.0);
        const Vec3 tilted[] = {{0, 0, 0}, {2, 0, 0}, {2, 0, 5}, {0, 0, 5}}; // a 2 x 5 rectangle in the xz plane
        QVERIFY(std::abs(polygonAreaMm2(tilted) - 10.0) < 1e-9);
        QCOMPARE(polygonAreaMm2(std::span<const Vec3>(square, 2)), 0.0);
    }

    void planesFromThreePoints()
    {
        auto p = planeFromPoints({0, 0, 5}, {1, 0, 5}, {0, 1, 5});
        QVERIFY(p.ok());
        QVERIFY(std::abs(std::abs(p.value().normal.z) - 1.0) < 1e-12);
        QVERIFY(std::abs(std::abs(p.value().signedDistance({7, -3, 9})) - 4.0) < 1e-12);
        QVERIFY(!planeFromPoints({0, 0, 0}, {1, 1, 1}, {2, 2, 2}).ok());
    }

    void sphereRoiStatisticsOnThePhantom()
    {
        auto ct = makeCtPhantom(64, 2.0);
        QVERIFY(ct.ok());
        const auto& v = *ct.value();
        // inside the bone sphere (centre x = 0.3 * 64 = 19.2 mm, radius 16 mm): all 1000 HU
        auto bone = sphereStatistics(v, {19.2, 0, 0}, 8.0);
        QVERIFY(bone.ok());
        QCOMPARE(bone.value().mean, 1000.0);
        QCOMPARE(bone.value().stddev, 0.0);
        // the voxel count approximates the sphere volume
        const double expected = 4.0 / 3.0 * kPi * 8.0 * 8.0 * 8.0;
        QVERIFY(std::abs(bone.value().volumeMm3 - expected) / expected < 0.08);
        // straddling the bone surface mixes values
        auto edge = sphereStatistics(v, {19.2 + 16.0, 0, 0}, 6.0);
        QVERIFY(edge.ok());
        QVERIFY(edge.value().stddev > 100.0);
        QCOMPARE(edge.value().max, 1000.0);
        QVERIFY(!sphereStatistics(v, {0, 0, 0}, -1.0).ok());
        QVERIFY(!sphereStatistics(v, {5000, 0, 0}, 3.0).ok()); // outside
    }

    void profilesAndThresholdVolumes()
    {
        auto ct = makeCtPhantom(64, 2.0);
        const auto& v = *ct.value();
        auto profile = intensityProfile(v, {-30, 0, 0}, {40, 0, 0}, 8);
        QVERIFY(profile.ok());
        QCOMPARE(profile.value().size(), std::size_t(8));
        QVERIFY(profile.value().front() < -600.0); // cavity
        QVERIFY(profile.value().back() > 900.0 || profile.value().back() == 40.0 || profile.value().back() < -900.0);
        QVERIFY(!intensityProfile(v, {0, 0, 0}, {1, 0, 0}, 1).ok());
        auto outside = intensityProfile(v, {0, 0, 0}, {500, 0, 0}, 4);
        QVERIFY(outside.ok() && std::isnan(outside.value().back()));

        // bone volume by threshold approximates the sphere (radius 0.25 * 64 = 16 mm)
        const double bone = thresholdVolumeMm3(v, 700, 3000);
        const double sphere = 4.0 / 3.0 * kPi * 16.0 * 16.0 * 16.0;
        QVERIFY(std::abs(bone - sphere) / sphere < 0.06);
        QCOMPARE(thresholdVolumeMm3(v, 5000, 6000), 0.0);
    }

    void landmarksConvertFramesAndMapToVoxels()
    {
        const Landmark lps{"Nasion", {10, 20, 30}, PatientFrame::LPS};
        const auto ras = convertLandmarks(std::span<const Landmark>(&lps, 1), PatientFrame::RAS);
        QCOMPARE(ras.size(), std::size_t(1));
        QCOMPARE(ras[0].name, std::string("Nasion"));
        QCOMPARE(ras[0].position.x, -10.0);
        QCOMPARE(ras[0].position.y, -20.0);
        QCOMPARE(ras[0].position.z, 30.0);
        QCOMPARE(int(ras[0].frame), int(PatientFrame::RAS));

        auto ct = makeCtPhantom(32, 2.0); // spans -31..31 mm in LPS, voxel (0,0,0) at (-31,-31,-31)
        const auto& v = *ct.value();
        auto idx = landmarkVoxel(v, {"centre", {0.9, 0.9, 0.9}, PatientFrame::LPS});
        QVERIFY(idx.ok());
        QCOMPARE(idx.value()[0], 16);
        // the same point given in RAS lands on the same voxel
        auto idx2 = landmarkVoxel(v, {"centre", {-0.9, -0.9, 0.9}, PatientFrame::RAS});
        QVERIFY(idx2.ok());
        QCOMPARE(idx2.value()[0], idx.value()[0]);
        QCOMPARE(idx2.value()[1], idx.value()[1]);
        QVERIFY(!landmarkVoxel(v, {"far", {500, 0, 0}, PatientFrame::LPS}).ok());
    }
};

QTEST_GUILESS_MAIN(TstMedical)
#include "tst_medical.moc"
