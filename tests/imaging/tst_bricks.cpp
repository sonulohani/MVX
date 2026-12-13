// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Brick layout, brick sources and the brick source library (CPU only).

#include <QtTest>

#include <cmath>

#include <mvx/imaging/BrickedVolume.hpp>
#include <mvx/imaging/Phantom.hpp>

using namespace mvx;
using Dims = std::array<int, 3>;

namespace {

/// 20 x 9 x 5 volume whose value is a unique function of the indices.
std::shared_ptr<const ImageVolume> ramp()
{
    VolumeGeometry g;
    g.dims = {20, 9, 5};
    std::vector<std::int16_t> v(static_cast<std::size_t>(g.voxelCount()));
    for (int k = 0; k < 5; ++k)
        for (int j = 0; j < 9; ++j)
            for (int i = 0; i < 20; ++i)
                v[(static_cast<std::size_t>(k) * 9 + j) * 20 + i] = static_cast<std::int16_t>(i + 100 * j + 1000 * k - 2000);
    return ImageVolume::create(g, std::move(v)).value();
}

std::int16_t voxelAt(const std::vector<std::byte>& brick, int S, int x, int y, int z)
{
    std::int16_t r;
    std::memcpy(&r, brick.data() + (static_cast<std::size_t>(z) * S * S + static_cast<std::size_t>(y) * S + x) * 2, 2);
    return r;
}

} // namespace

class TstBricks : public QObject {
    Q_OBJECT
private slots:
    void layoutLevels()
    {
        auto l = BrickLayout::create({100, 70, 33}, 32);
        QVERIFY(l.ok());
        const BrickLayout& lay = l.value();
        QCOMPARE(lay.slotDim(), 34);
        QCOMPARE(lay.levelCount(), 3); // 100 -> 50 -> 25: one brick at level 2
        QCOMPARE(lay.levelDims(0), (Dims{100, 70, 33}));
        QCOMPARE(lay.levelDims(1), (Dims{50, 35, 17}));
        QCOMPARE(lay.levelDims(2), (Dims{25, 18, 9}));
        QCOMPARE(lay.brickCounts(0), (Dims{4, 3, 2}));
        QCOMPARE(lay.brickCounts(2), (Dims{1, 1, 1}));
        QVERIFY(lay.contains({0, 3, 2, 1}));
        QVERIFY(!lay.contains({0, 4, 0, 0}));
        QVERIFY(!lay.contains({3, 0, 0, 0}));
    }

    void layoutRejectsBadInput()
    {
        QVERIFY(!BrickLayout::create({0, 1, 1}, 32).ok());
        QVERIFY(!BrickLayout::create({10, 10, 10}, 4).ok());
        QVERIFY(!BrickLayout::create({10, 10, 10}, 300).ok());
        QVERIFY(BrickLayout::create({1, 1, 1}, 8).ok()); // a single brick, a single level
        QCOMPARE(BrickLayout::create({1, 1, 1}, 8).value().levelCount(), 1);
    }

    void keysPackUniquely()
    {
        QVERIFY((BrickKey{1, 2, 3, 4}.packed() != BrickKey{1, 2, 4, 3}.packed()));
        QVERIFY((BrickKey{0, 1, 0, 0}.packed() != BrickKey{1, 0, 0, 0}.packed()));
    }

    void imageSourceBrickContents()
    {
        auto src = ImageVolumeBrickSource::create(ramp(), 8);
        QVERIFY(src.ok());
        const BrickLayout& lay = src.value()->layout();
        QCOMPARE(lay.brickCounts(0), (Dims{3, 2, 1}));
        const int S = lay.slotDim();
        std::vector<std::byte> out(lay.slotVoxels() * 2);

        // brick (1, 0, 0): interior x 8..15, one border voxel each side; y and z clamp at the edge
        QVERIFY(src.value()->readBrick({0, 1, 0, 0}, out).ok());
        for (int z = 0; z < S; ++z)
            for (int y = 0; y < S; ++y)
                for (int x = 0; x < S; ++x) {
                    const int sx = std::clamp(7 + x, 0, 19), sy = std::clamp(-1 + y, 0, 8), sz = std::clamp(-1 + z, 0, 4);
                    QCOMPARE(int(voxelAt(out, S, x, y, z)), sx + 100 * sy + 1000 * sz - 2000);
                }
    }

    void imageSourceCoarseLevelIsDownsample()
    {
        auto vol = ramp();
        auto src = ImageVolumeBrickSource::create(vol, 8);
        QVERIFY(src.ok());
        const BrickLayout& lay = src.value()->layout();
        QCOMPARE(lay.levelCount(), 3); // x: 20 -> 10 -> 5, the first level that fits one brick
        auto ds = vol->downsampled(2).value();
        const int top = lay.topLevel();
        QCOMPARE(top, 2);
        QCOMPARE(lay.brickCounts(top), (Dims{1, 1, 1}));
        auto ds2 = ds->downsampled(2).value();
        const int S = lay.slotDim();
        std::vector<std::byte> out(lay.slotVoxels() * 2);
        QVERIFY(src.value()->readBrick({top, 0, 0, 0}, out).ok());
        const auto dims = ds2->geometry().dims;
        for (int z = 0; z < dims[2]; ++z)
            for (int y = 0; y < dims[1]; ++y)
                for (int x = 0; x < dims[0]; ++x)
                    QCOMPARE(double(voxelAt(out, S, x + 1, y + 1, z + 1)), ds2->stored(x, y, z));
    }

    void imageSourceRangesAreConservative()
    {
        auto phantom = makeCtPhantom(32, 2.0).value();
        auto src = ImageVolumeBrickSource::create(phantom, 8).value();
        const BrickLayout& lay = src->layout();
        std::vector<std::byte> out(lay.slotVoxels() * 2);
        for (int l = 0; l < lay.levelCount(); ++l) {
            const auto c = lay.brickCounts(l);
            for (int z = 0; z < c[2]; ++z)
                for (int y = 0; y < c[1]; ++y)
                    for (int x = 0; x < c[0]; ++x) {
                        const auto r = src->brickRange({l, x, y, z});
                        QVERIFY(r.has_value());
                        QVERIFY(src->readBrick({l, x, y, z}, out).ok());
                        for (std::size_t i = 0; i < lay.slotVoxels(); ++i) {
                            std::int16_t v;
                            std::memcpy(&v, out.data() + i * 2, 2);
                            QVERIFY(v >= r->lo && v <= r->hi);
                        }
                    }
        }
        // the root covers everything, so its range is the volume's range
        const auto root = src->brickRange({lay.topLevel(), 0, 0, 0});
        QCOMPARE(root->lo, phantom->minValue());
        QCOMPARE(root->hi, phantom->maxValue());
    }

    void imageSourceRejectsBadRequests()
    {
        auto src = ImageVolumeBrickSource::create(ramp(), 8).value();
        std::vector<std::byte> good(src->layout().slotVoxels() * 2), bad(10);
        QVERIFY(!src->readBrick({0, 5, 0, 0}, good).ok());
        QVERIFY(!src->readBrick({0, 0, 0, 0}, bad).ok());
        QVERIFY(!src->brickRange({9, 0, 0, 0}).has_value());
        QVERIFY(!ImageVolumeBrickSource::create(nullptr, 8).ok());
    }

    void functionSourceEvaluatesTheFunction()
    {
        BrickedVolumeInfo info;
        info.geometry.dims = {40, 40, 40};
        info.type = VoxelType::UInt16;
        info.brickSize = 16;
        // value = 10 * x + y (stored units); level-0 voxel (i, j, k) is at (i, j, k)
        auto src = FunctionBrickSource::create(info, [](double x, double y, double) { return 10.0 * x + y; });
        QVERIFY(src.ok());
        const BrickLayout& lay = src.value()->layout();
        const int S = lay.slotDim();
        std::vector<std::byte> out(lay.slotVoxels() * 2);
        QVERIFY(src.value()->readBrick({0, 1, 0, 0}, out).ok()); // interior x 16..31
        std::uint16_t v;
        std::memcpy(&v, out.data() + (static_cast<std::size_t>(3) * S * S + 5 * S + 4) * 2, 2); // x=15+4-... voxel (19, 4, 2)
        QCOMPARE(int(v), 10 * 19 + 4);

        // a coarse voxel averages its block: the linear field is reproduced at the block centre
        QVERIFY(src.value()->readBrick({1, 0, 0, 0}, out).ok());
        std::memcpy(&v, out.data() + (static_cast<std::size_t>(1) * S * S + 1 * S + 1) * 2, 2); // level-1 voxel (0, 0, 0)
        QCOMPARE(int(v), int(std::llround(10 * 0.5 + 0.5))); // centre of voxels 0..1 is (0.5, 0.5)
    }

    void functionSourceClampsToTheStoredType()
    {
        BrickedVolumeInfo info;
        info.geometry.dims = {10, 10, 10};
        info.type = VoxelType::UInt8;
        info.brickSize = 8;
        auto src = FunctionBrickSource::create(info, [](double x, double, double) { return x < 5 ? -50.0 : 900.0; });
        std::vector<std::byte> out(src.value()->layout().slotVoxels());
        QVERIFY(src.value()->readBrick({0, 0, 0, 0}, out).ok());
        QCOMPARE(int(std::to_integer<unsigned>(out.front())), 0);   // clamped up
        QCOMPARE(int(std::to_integer<unsigned>(out[8])), 255);      // clamped down
        QVERIFY(!FunctionBrickSource::create(info, nullptr).ok());
    }

    void libraryHandles()
    {
        BrickedVolumeLibrary lib;
        auto a = ImageVolumeBrickSource::create(ramp(), 8).value();
        auto h = lib.add(a);
        QVERIFY(h.ok());
        QCOMPARE(lib.size(), std::size_t(1));
        QCOMPARE(lib.revision(h.value()), std::uint64_t(1));
        QVERIFY(lib.source(h.value()) == a);
        QVERIFY(lib.update(h.value(), a).ok());
        QCOMPARE(lib.revision(h.value()), std::uint64_t(2));
        QVERIFY(lib.remove(h.value()));
        QVERIFY(!lib.contains(h.value()));
        QVERIFY(lib.source(h.value()) == nullptr);
        QCOMPARE(lib.revision(h.value()), std::uint64_t(0));
        QVERIFY(!lib.remove(h.value()));
        QVERIFY(!lib.add(nullptr).ok());
        // a handle from another library is not accepted
        BrickedVolumeLibrary other;
        auto h2 = other.add(a).value();
        QVERIFY(!lib.contains(h2));
    }
};

QTEST_GUILESS_MAIN(TstBricks)
#include "tst_bricks.moc"
