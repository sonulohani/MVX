// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// The CPU side of segmentation: label storage, tables, library revisions and geometry.

#include <QtTest>

#include <mvx/segmentation/LabelVolumeLibrary.hpp>
#include <mvx/segmentation/SegmentationPhantom.hpp>

using namespace mvx;

namespace {
VolumeGeometry cube(int n)
{
    VolumeGeometry g;
    g.dims = {n, n, n};
    return g;
}
} // namespace

class LabelVolumeTest : public QObject {
    Q_OBJECT
private slots:
    void storesEveryWidthExactly()
    {
        const auto v8 = LabelVolume::create(cube(2), std::vector<std::uint8_t>{0, 1, 2, 3, 4, 5, 6, 255});
        const auto v16 = LabelVolume::create(cube(2), std::vector<std::uint16_t>{0, 256, 2, 3, 4, 5, 6, 65535});
        const auto v32 =
            LabelVolume::create(cube(2), std::vector<std::uint32_t>{0, 65536, 2, 3, 4, 5, 16777217, 4294967295u});
        QVERIFY(v8 && v16 && v32);
        QCOMPARE(v8.value()->label(1, 1, 1), 255u);
        QCOMPARE(v16.value()->label(1, 0, 0), 256u);
        QCOMPARE(v16.value()->label(1, 1, 1), 65535u);
        QCOMPARE(v32.value()->label(1, 0, 0), 65536u);
        QCOMPARE(v32.value()->label(0, 1, 1), 16777217u); // not representable as a float
        QCOMPARE(v32.value()->label(1, 1, 1), 4294967295u);
        QCOMPARE(v32.value()->presentLabels().size(), std::size_t{7});
    }

    void rejectsMismatchedData()
    {
        QVERIFY(!LabelVolume::create(cube(2), std::vector<std::uint8_t>(7)));
        VolumeGeometry bad = cube(2);
        bad.spacing.y = 0;
        QVERIFY(!LabelVolume::create(bad, std::vector<std::uint8_t>(8)));
    }

    void labelAtIsNearestAndBounded()
    {
        std::vector<std::uint16_t> voxels(8, 0);
        voxels[1] = 7; // (1, 0, 0)
        VolumeGeometry g = cube(2);
        g.spacing = {2, 3, 4};
        g.origin = {10, 20, 30};
        const auto v = LabelVolume::create(g, voxels).value();
        QCOMPARE(v->labelAt({12, 20, 30}).value(), 7u);
        QCOMPARE(v->labelAt({11.01, 20, 30}).value(), 7u);
        QCOMPARE(v->labelAt({10.99, 20, 30}).value(), 0u); // background, inside
        QVERIFY(!v->labelAt({13.1, 20, 30}));              // outside the box
        QVERIFY(!v->labelAt({12, 20, 24}));
    }

    void marksOccupiedBlocks()
    {
        std::vector<std::uint8_t> voxels(17 * 17 * 17, 0);
        voxels.back() = 1;
        const auto v = LabelVolume::create(cube(17), voxels).value();
        QCOMPARE(v->occupancyDims()[0], 3);
        QCOMPARE(int(v->occupancy().back()), 1);
        QCOMPARE(int(v->occupancy().front()), 0);
    }

    void tableKeepsOneEntryPerId()
    {
        LabelTable t;
        t.set({5, "b", {1, 0, 0}, 2.0f});
        t.set({3, "a"});
        t.set({5, "c"});
        t.set({0, "background"});
        QCOMPARE(t.size(), std::size_t{2});
        QCOMPARE(t.labels()[0].id, 3u);
        QCOMPARE(QString::fromStdString(t.find(5)->name), QStringLiteral("c"));
        QVERIFY(!t.find(4));
        QCOMPARE(t.resolve(4).color, defaultLabelColor(4));
        QVERIFY(t.resolve(4).visible && t.resolve(4).pickable);
        QVERIFY(t.remove(3));
        QVERIFY(!t.remove(3));
    }

    void libraryRevisesVoxelsAndLabelsSeparately()
    {
        LabelVolumeLibrary lib;
        const auto v = LabelVolume::create(cube(2), std::vector<std::uint8_t>(8, 1)).value();
        const auto h = lib.add(v).value();
        const LabelSnapshot first = lib.snapshot(h);
        QVERIFY(lib.setLabel(h, {1, "one"}));
        const LabelSnapshot named = lib.snapshot(h);
        QCOMPARE(named.revision, first.revision);
        QVERIFY(named.tableRevision != first.tableRevision);
        QCOMPARE(first.table->size(), std::size_t{0}); // the old snapshot is unchanged
        QVERIFY(lib.update(h, LabelVolume::create(cube(2), std::vector<std::uint8_t>(8, 2)).value()));
        QVERIFY(lib.snapshot(h).revision != first.revision);
        QCOMPARE(first.volume->label(0, 0, 0), 1u);
        QVERIFY(!lib.setLabel(h, {0, "background"}));

        QVERIFY(lib.remove(h));
        QVERIFY(!lib.snapshot(h));
        const auto reused = lib.add(v).value();
        QVERIFY(!(reused == h));
        QVERIFY(!lib.snapshot(h)); // stale handle
        LabelVolumeLibrary other;
        QVERIFY(!other.snapshot(reused)); // foreign handle
    }

    void phantomHasItsStructuresOnBothGrids()
    {
        SegmentedPhantomOptions o;
        o.ctSize = 48;
        o.ctSpacingMm = 4;
        o.labelSize = 64;
        o.labelRotation = 0.4;
        const auto p = makeSegmentedPhantom(o).value();
        QCOMPARE(p.labels->presentLabels().size(), std::size_t{6});
        QCOMPARE(p.labels->presentLabels().back(), phantomLabels::Lesion);
        // the centre of the vertebra is bone in the CT and labelled in the rotated map
        const Vec3 vertebra{0, 0.40 * 96, 0};
        QCOMPARE(p.labels->labelAt(vertebra).value(), phantomLabels::Vertebra);
        QCOMPARE(p.ct->sample(vertebra).value(), 700.0);
        o.labelType = LabelType::UInt8;
        QCOMPARE(makeSegmentedPhantom(o).value().labels->presentLabels().back(), phantomLabels::LesionNarrow);
    }
};

QTEST_APPLESS_MAIN(LabelVolumeTest)
#include "tst_label_volume.moc"
