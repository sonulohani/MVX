// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// The CPU half of volume streaming: LOD cut, cache limits, empty-space skipping, culling, upload budget.
// No GPU needed; the loader threads are real.

#include <QtTest>

#include <chrono>
#include <set>
#include <thread>

#include <mvx/imaging/Phantom.hpp>
#include <mvx/volume/BrickStreamer.hpp>

using namespace mvx;

namespace {

constexpr int kSize = 64;      // voxels per axis
constexpr double kSpacing = 2; // mm
constexpr int kBrick = 16;     // 4 x 4 x 4 level-0 bricks, 3 levels (64, 32, 16)

struct Rig {
    std::shared_ptr<ImageVolumeBrickSource> source;
    std::unique_ptr<BrickStreamer> streamer;
    std::vector<BrickUpload> uploads;
};

/// An orthographic view down -Z over the whole phantom. `pixelScale` is mm per pixel: 0.5 asks for level 0
/// (voxels are 2 mm), 8 for the 16-brick root (level 2).
StreamView viewFor(double pixelScale)
{
    StreamView v;
    // tex box [0,1]^3 -> world: the phantom is centred on the origin, 128 mm wide
    v.texToWorld = translation({-64, -64, -64}) * scaling({128, 128, 128});
    v.cameraWorld = {0, 0, 300};
    v.perspective = false;
    v.pixelScale = pixelScale;
    return v;
}

bool makeRig(Rig& rig, std::array<int, 3> grid, int uploadsPerUpdate = 8)
{
    auto phantom = makeCtPhantom(kSize, kSpacing);
    if (!phantom)
        return false;
    auto src = ImageVolumeBrickSource::create(phantom.value(), kBrick);
    if (!src)
        return false;
    rig.source = src.value();
    StreamerConfig cfg;
    cfg.slotGrid = grid;
    cfg.uploadsPerUpdate = uploadsPerUpdate;
    cfg.loaderThreads = 2;
    auto s = BrickStreamer::create(rig.source, cfg);
    if (!s)
        return false;
    rig.streamer = std::move(s).value();
    return true;
}

/// Runs update() until the streamer settles; returns the number of frames it took (-1: did not settle).
int settle(Rig& rig, const StreamView& view, int maxFrames = 2000)
{
    for (int f = 0; f < maxFrames; ++f) {
        auto up = rig.streamer->update(view);
        for (auto& u : up)
            rig.uploads.push_back(std::move(u));
        if (rig.streamer->settled())
            return f;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return -1;
}

/// Page table texel (a = level + 1, 0 = nothing) at a level-0 cell.
int levelCodeAt(const BrickStreamer& s, int x, int y, int z)
{
    const auto d = s.pageTableDims();
    return s.pageTable()[((static_cast<std::size_t>(z) * d[1] + y) * d[0] + x) * 4 + 3];
}

} // namespace

class TstBrickStreamer : public QObject {
    Q_OBJECT
private slots:
    void createChecksInput()
    {
        QVERIFY(!BrickStreamer::create(nullptr, {}).ok());
        Rig rig;
        QVERIFY(makeRig(rig, {4, 4, 4}));
        StreamerConfig bad;
        bad.slotGrid = {0, 4, 4};
        QVERIFY(!BrickStreamer::create(rig.source, bad).ok());
        StreamerConfig tiny;
        tiny.maxPageTableDim = 2; // the volume needs 4 cells per axis
        QVERIFY(!BrickStreamer::create(rig.source, tiny).ok());
        QCOMPARE(rig.streamer->pageTableDims(), (std::array<int, 3>{4, 4, 4}));
        QCOMPARE(rig.streamer->slotCount(), 64);
        QCOMPARE(rig.streamer->layout().levelCount(), 3);
    }

    void closeViewLoadsFullResolution()
    {
        Rig rig;
        QVERIFY(makeRig(rig, {8, 8, 8}));
        QVERIFY(settle(rig, viewFor(0.5)) >= 0);
        const auto st = rig.streamer->stats();
        QVERIFY(st.settled);
        QCOMPARE(st.leaves, 64);
        QCOMPARE(st.leavesResident, 64);
        QCOMPARE(st.residentPerLevel[0], 64);
        QCOMPARE(st.effectiveLodBias, 1.0);
        for (int z = 0; z < 4; ++z)
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x)
                    QCOMPARE(levelCodeAt(*rig.streamer, x, y, z), 1); // level 0
    }

    void farViewLoadsOnlyTheRoot()
    {
        Rig rig;
        QVERIFY(makeRig(rig, {8, 8, 8}));
        QVERIFY(settle(rig, viewFor(8.0)) >= 0);
        const auto st = rig.streamer->stats();
        QCOMPARE(st.leaves, 1);
        QCOMPARE(int(st.bricksLoaded), 1); // nothing else was even read
        for (int z = 0; z < 4; ++z)
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x)
                    QCOMPARE(levelCodeAt(*rig.streamer, x, y, z), 3); // level 2 covers every cell
    }

    void perspectiveUsesDistance()
    {
        // camera close to the +z face: the near bricks want finer levels than the far ones
        Rig rig;
        QVERIFY(makeRig(rig, {8, 8, 8}));
        StreamView v = viewFor(0.0);
        v.perspective = true;
        v.pixelScale = 0.05; // mm per pixel per mm of distance
        v.cameraWorld = {0, 0, 100};
        QVERIFY(settle(rig, v) >= 0);
        int nearLevel = 99, farLevel = -1;
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x) {
                nearLevel = std::min(nearLevel, levelCodeAt(*rig.streamer, x, y, 3));
                farLevel = std::max(farLevel, levelCodeAt(*rig.streamer, x, y, 0));
            }
        QVERIFY2(nearLevel < farLevel, qPrintable(QStringLiteral("near %1 far %2").arg(nearLevel).arg(farLevel)));
    }

    void smallCacheCoarsensTheView()
    {
        // 8 slots cannot hold 64 bricks: the cut is coarsened until it fits, the cache never overflows
        Rig rig;
        QVERIFY(makeRig(rig, {2, 2, 2}));
        QVERIFY(settle(rig, viewFor(0.5)) >= 0);
        const auto st = rig.streamer->stats();
        QVERIFY(st.effectiveLodBias > 1.0);
        QVERIFY(st.slotsUsed <= 8);
        QVERIFY(st.leaves < 64);
        QCOMPARE(st.leavesResident, st.leaves);
        for (int z = 0; z < 4; ++z)
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x)
                    QVERIFY(levelCodeAt(*rig.streamer, x, y, z) > 0); // every cell shows something
    }

    void movingTheCameraEvictsAndReloads()
    {
        Rig rig;
        QVERIFY(makeRig(rig, {2, 2, 2}));
        StreamView near = viewFor(0.5);
        near.perspective = true;
        near.pixelScale = 0.02;
        near.cameraWorld = {-50, -50, 60};
        StreamView other = near;
        other.cameraWorld = {50, 50, -60};
        QVERIFY(settle(rig, near) >= 0);
        const auto before = rig.streamer->stats();
        QVERIFY(settle(rig, other) >= 0);
        const auto after = rig.streamer->stats();
        QVERIFY(after.bricksLoaded > before.bricksLoaded);
        QVERIFY(after.evictions > 0);
        QVERIFY(after.slotsUsed <= 8);
        QVERIFY(after.settled);
    }

    void emptySpaceIsNeverLoaded()
    {
        Rig rig;
        QVERIFY(makeRig(rig, {8, 8, 8}));
        StreamView v = viewFor(0.5);
        v.mayContribute = [](const StoredRange& r) { return r.hi >= 500; }; // only bone (1000 HU) shows
        v.visibilityRevision = 1;
        QVERIFY(settle(rig, v) >= 0);
        const auto st = rig.streamer->stats();
        QVERIFY(st.bricksLoaded > 0);
        QVERIFY2(st.bricksLoaded < 30, qPrintable(QString::number(st.bricksLoaded)));
        QVERIFY(st.emptyLeaves > 0);
        // a cell far from the bone sphere (at +x) has no data
        QCOMPARE(levelCodeAt(*rig.streamer, 0, 0, 0), 0);
        // the bone sphere sits at x = +19 mm, i.e. voxel ~ 41 -> cell 2
        QCOMPARE(levelCodeAt(*rig.streamer, 2, 2, 2), 1);
    }

    void discoveringEmptyBricksRefinesTheCoarsenedCut()
    {
        // A source without ranges: emptiness is only found by loading. 64 level-0 bricks would not fit the 27
        // slots, so the first plan coarsens; once the loaded bricks turn out invisible, the cut must refine
        // again to full resolution for the few that remain.
        struct NoRanges final : IBrickSource {
            std::shared_ptr<ImageVolumeBrickSource> inner;
            const BrickedVolumeInfo& info() const noexcept override { return inner->info(); }
            Result<void> readBrick(const BrickKey& k, std::span<std::byte> out) const override
            {
                return inner->readBrick(k, out);
            }
        };
        auto source = std::make_shared<NoRanges>();
        source->inner = ImageVolumeBrickSource::create(makeCtPhantom(kSize, kSpacing).value(), kBrick).value();
        StreamerConfig cfg;
        cfg.slotGrid = {3, 3, 3};
        auto made = BrickStreamer::create(source, cfg);
        QVERIFY(made.ok());
        Rig rig;
        rig.streamer = std::move(made).value();

        StreamView v = viewFor(0.5);
        v.mayContribute = [](const StoredRange& r) { return r.hi >= 500; };
        v.visibilityRevision = 1;
        QVERIFY(settle(rig, v) >= 0);
        const auto st = rig.streamer->stats();
        QCOMPARE(st.effectiveLodBias, 1.0);
        QVERIFY(st.emptyLeaves > 0);
        QCOMPARE(st.leavesResident, st.leaves);
        QVERIFY(st.leaves < 27);
        QCOMPARE(levelCodeAt(*rig.streamer, 2, 2, 2), 1); // the bone is at full resolution
    }

    void changingTheTransferFunctionLoadsWhatBecameVisible()
    {
        Rig rig;
        QVERIFY(makeRig(rig, {8, 8, 8}));
        StreamView v = viewFor(0.5);
        v.mayContribute = [](const StoredRange& r) { return r.hi >= 500; };
        v.visibilityRevision = 1;
        QVERIFY(settle(rig, v) >= 0);
        const auto bone = rig.streamer->stats().bricksLoaded;

        v.mayContribute = [](const StoredRange&) { return true; }; // everything shows now
        v.visibilityRevision = 2;
        QVERIFY(settle(rig, v) >= 0);
        const auto all = rig.streamer->stats();
        QVERIFY(all.bricksLoaded > bone);
        QCOMPARE(all.leavesResident, all.leaves);
        QCOMPARE(levelCodeAt(*rig.streamer, 0, 0, 0), 1);
    }

    void cullsWhatTheCameraDoesNotSee()
    {
        Rig rig;
        QVERIFY(makeRig(rig, {8, 8, 8}));
        StreamView v = viewFor(0.5);
        // orthographic window x in [-64, -1], y and z unrestricted: the left half of the volume
        const Mat4 view = translation({0, 0, -300});
        const Mat4 proj = orthographic(-64, -1, -64, 64, 1, 1000);
        v.viewProjection = toFloat(proj * view);
        QVERIFY(settle(rig, v) >= 0);
        QCOMPARE(rig.streamer->stats().leaves, 32); // two of four brick columns
        QCOMPARE(levelCodeAt(*rig.streamer, 3, 0, 0), 0);
        QCOMPARE(levelCodeAt(*rig.streamer, 0, 0, 0), 1);
    }

    void sliceViewLoadsOnlyTheSlab()
    {
        Rig rig;
        QVERIFY(makeRig(rig, {8, 8, 8}));
        StreamView v = viewFor(0.5);
        v.slicePlaneTex = std::array<double, 4>{0, 0, 1, 0.1}; // z = 0.1 of the box: inside the first brick row
        QVERIFY(settle(rig, v) >= 0);
        const auto st = rig.streamer->stats();
        QCOMPARE(st.leaves, 16);
        QCOMPARE(levelCodeAt(*rig.streamer, 1, 1, 0), 1);
        QCOMPARE(levelCodeAt(*rig.streamer, 1, 1, 3), 0);
    }

    void uploadBudgetPerUpdate()
    {
        Rig rig;
        QVERIFY(makeRig(rig, {8, 8, 8}, 3));
        const StreamView v = viewFor(0.5);
        std::size_t most = 0;
        for (int f = 0; f < 2000 && !(rig.streamer->settled()); ++f) {
            const auto up = rig.streamer->update(v);
            most = std::max(most, up.size());
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        QVERIFY(rig.streamer->settled());
        QVERIFY(most <= 3);
        QVERIFY(most > 0);
    }

    void uploadDataIsTheBrickReadyForTheGpu()
    {
        Rig rig;
        QVERIFY(makeRig(rig, {8, 8, 8}));
        QVERIFY(settle(rig, viewFor(8.0)) >= 0);
        QCOMPARE(rig.uploads.size(), std::size_t(1));
        const BrickUpload& up = rig.uploads.front();
        const BrickLayout& lay = rig.streamer->layout();
        QCOMPARE(up.key.level, lay.topLevel());
        QCOMPARE(up.data.size(), lay.slotVoxels() * 2);

        std::vector<std::byte> raw(up.data.size());
        QVERIFY(rig.source->readBrick(up.key, raw).ok());
        for (std::size_t i = 0; i < lay.slotVoxels(); ++i) {
            std::int16_t native;
            std::uint16_t uploaded;
            std::memcpy(&native, raw.data() + i * 2, 2);
            std::memcpy(&uploaded, up.data.data() + i * 2, 2);
            QCOMPARE(int(uploaded), int(native) + 32768); // Int16 is biased so R16 normalises it
        }
        // and the root went to slot 0, whose coordinates the page table carries
        QCOMPARE(int(rig.streamer->pageTable()[0]), 0);
    }

    void pageTableDirtyTracking()
    {
        Rig rig;
        QVERIFY(makeRig(rig, {8, 8, 8}));
        auto first = rig.streamer->takeDirtySlices();
        QVERIFY(first.has_value());
        QCOMPARE(first->first, 0);
        QCOMPARE(first->second, 3);
        QVERIFY(!rig.streamer->takeDirtySlices().has_value());

        QVERIFY(settle(rig, viewFor(8.0)) >= 0);
        QVERIFY(rig.streamer->takeDirtySlices().has_value()); // the root arrived
        // nothing changes while the view stays: no more dirty slices
        QVERIFY(rig.streamer->update(viewFor(8.0)).empty());
        QVERIFY(!rig.streamer->takeDirtySlices().has_value());
    }

    void idleViewDoesNoWork()
    {
        Rig rig;
        QVERIFY(makeRig(rig, {8, 8, 8}));
        QVERIFY(settle(rig, viewFor(0.5)) >= 0);
        const auto a = rig.streamer->stats();
        for (int i = 0; i < 20; ++i)
            QVERIFY(rig.streamer->update(viewFor(0.5)).empty());
        const auto b = rig.streamer->stats();
        QCOMPARE(b.bricksLoaded, a.bricksLoaded);
        QCOMPARE(b.evictions, a.evictions);
        QVERIFY(rig.streamer->settled());
    }

    void resetDropsEverything()
    {
        Rig rig;
        QVERIFY(makeRig(rig, {8, 8, 8}));
        QVERIFY(settle(rig, viewFor(0.5)) >= 0);
        rig.streamer->reset();
        QCOMPARE(rig.streamer->stats().slotsUsed, 0);
        QCOMPARE(levelCodeAt(*rig.streamer, 1, 1, 1), 0);
        QVERIFY(rig.streamer->takeDirtySlices().has_value());
        QVERIFY(settle(rig, viewFor(0.5)) >= 0);
        QCOMPARE(rig.streamer->stats().leavesResident, 64);
    }

    void failedBricksDoNotStallTheStream()
    {
        struct Broken final : IBrickSource {
            std::shared_ptr<ImageVolumeBrickSource> inner;
            const BrickedVolumeInfo& info() const noexcept override { return inner->info(); }
            Result<void> readBrick(const BrickKey& k, std::span<std::byte> out) const override
            {
                if (k.level == 0 && k.x == 1)
                    return makeError(ErrorCode::Internal, "disk error");
                return inner->readBrick(k, out);
            }
        };
        auto phantom = makeCtPhantom(kSize, kSpacing).value();
        auto broken = std::make_shared<Broken>();
        broken->inner = ImageVolumeBrickSource::create(phantom, kBrick).value();
        StreamerConfig cfg;
        cfg.slotGrid = {8, 8, 8};
        auto s = BrickStreamer::create(broken, cfg);
        QVERIFY(s.ok());
        Rig rig;
        rig.streamer = std::move(s).value();
        QVERIFY(settle(rig, viewFor(0.5)) >= 0);
        const auto st = rig.streamer->stats();
        QCOMPARE(int(st.loadFailures), 16);
        QVERIFY(st.settled);
        QCOMPARE(levelCodeAt(*rig.streamer, 1, 0, 0), 0);
        QCOMPARE(levelCodeAt(*rig.streamer, 0, 0, 0), 1);
    }
};

QTEST_GUILESS_MAIN(TstBrickStreamer)
#include "tst_brick_streamer.moc"
