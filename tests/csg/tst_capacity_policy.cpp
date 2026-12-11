// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// CPU-only: the CSG storage plan (fragments per pixel, layers, the 256 MiB cap).

#include <QtTest>

#include <mvx/csg/CsgCapacity.hpp>

using namespace mvx;

class TstCapacityPolicy : public QObject {
    Q_OBJECT
private slots:
    void defaultsFitSmallViews()
    {
        const auto c = csgPlanCapacity(512, 512, csg::kDefaultFragmentsPerPixel, csg::kDefaultLayers);
        QVERIFY(c.ok);
        QCOMPARE(c.fragmentsPerPixel, 16);
        QCOMPARE(c.maxLayers, 4);
        QVERIFY(!c.reduced);
        QCOMPARE(c.storageBytes, std::uint64_t{512} * 512 * (4 + 16 * 16));
    }
    void settingsAreClamped()
    {
        auto c = csgPlanCapacity(64, 64, 1000, 1000);
        QCOMPARE(c.fragmentsPerPixel, 64);
        QCOMPARE(c.maxLayers, csg::kMaxResultSurfaces); // 32 requested, 12 result surfaces per pixel
        QVERIFY(c.reduced);
        c = csgPlanCapacity(64, 64, -3, 0);
        QCOMPARE(c.fragmentsPerPixel, 1);
        QCOMPARE(c.maxLayers, 1);
    }
    void layersAboveTheResultCapAreReduced()
    {
        QCOMPARE(csgPlanCapacity(64, 64, 8, 12).maxLayers, 12);
        QVERIFY(!csgPlanCapacity(64, 64, 8, 12).reduced);
        QCOMPARE(csgPlanCapacity(64, 64, 8, 13).maxLayers, 12);
        QVERIFY(csgPlanCapacity(64, 64, 8, 13).reduced);
    }
    void storageNeverExceedsTheCap()
    {
        for (auto [w, h] : {std::pair{1920, 1080}, {3840, 2160}, {7680, 4320}}) {
            const auto c = csgPlanCapacity(w, h, 64, 4);
            if (!c.ok)
                continue;
            QVERIFY(c.storageBytes <= csg::kFragmentStorageCapBytes);
            // one more fragment per pixel would not fit (unless the request itself was met)
            if (c.fragmentsPerPixel < 64) {
                const std::uint64_t more = std::uint64_t(w) * h * (4 + std::uint64_t(c.fragmentsPerPixel + 1) * 16);
                QVERIFY(more > csg::kFragmentStorageCapBytes);
            }
        }
    }
    void fullHdReducesFragmentsPerPixel()
    {
        const auto c = csgPlanCapacity(1920, 1080, 64, 4);
        QVERIFY(c.ok);
        QVERIFY(c.fragmentsPerPixel < 64);
        QVERIFY(c.reduced);
        QCOMPARE(c.fragmentsPerPixel, 7); // 256 MiB / 2'073'600 px = 129 B/px -> (129 - 4) / 16
    }
    void aViewTooLargeForOneFragmentFails()
    {
        QVERIFY(!csgPlanCapacity(20000, 20000, 1, 1).ok);
        QVERIFY(!csgPlanCapacity(0, 100, 4, 4).ok);
    }
    void customCap()
    {
        const auto c = csgPlanCapacity(100, 100, 16, 4, 100 * 100 * (4 + 16 * 2));
        QVERIFY(c.ok);
        QCOMPARE(c.fragmentsPerPixel, 2);
    }
};

QTEST_APPLESS_MAIN(TstCapacityPolicy)
#include "tst_capacity_policy.moc"
