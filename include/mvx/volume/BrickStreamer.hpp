// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <mvx/core/Math.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/imaging/BrickedVolume.hpp>
#include <mvx/volume/Export.hpp>

namespace mvx {

/// What the streamer needs to know about the camera and the display of one frame.
struct StreamView {
    Mat4 texToWorld;                    ///< the volume's level-0 unit box [0,1]^3 -> world
    Vec3 cameraWorld;
    /// world -> clip, as handed to the GPU (`RenderView::viewProjection`). Used to skip bricks outside the
    /// view; without it nothing is culled.
    std::optional<Mat4f> viewProjection;
    /// Size of one pixel in world units: `distance * pixelScale` when `perspective`, else `pixelScale`.
    /// From a projection matrix P: `2 / (P(1,1) * viewportHeight)`.
    bool perspective = true;
    double pixelScale = 1e-3;
    /// 1 = about one voxel per pixel; larger is coarser (fewer bricks), smaller is finer.
    double lodBias = 1.0;
    /// MPR: only bricks the plane cuts are needed. The plane is n.p = w in level-0 texture space.
    std::optional<std::array<double, 4>> slicePlaneTex;
    /// Optional: false when nothing in this stored-value range is visible (transparent under the transfer
    /// function). Such bricks are never uploaded. `visibilityRevision` must change whenever the answer does.
    std::function<bool(const StoredRange&)> mayContribute;
    std::uint64_t visibilityRevision = 0;
};

struct StreamerConfig {
    /// The brick cache is a 3D grid of slots; slot i sits at (i % x, (i / x) % y, i / (x * y)). Each count
    /// must be 1..255.
    std::array<int, 3> slotGrid{8, 8, 8};
    int loaderThreads = 2;
    /// At most this many bricks are handed out per update(), which bounds the GPU upload per frame.
    int uploadsPerUpdate = 8;
    /// The page table has one entry per level-0 brick; the volume must not need more than this per axis.
    int maxPageTableDim = 2048;
};

/// A brick to copy into the cache slot `slot`: `data` is slotDim()^3 voxels, ready for the GPU (Int16 is
/// biased to unsigned, see ImageVolume::textureEncoding).
struct BrickUpload {
    int slot = 0;
    BrickKey key;
    std::vector<std::byte> data;
};

struct StreamerStats {
    int slotCount = 0;
    int slotsUsed = 0;
    int leaves = 0;            ///< bricks the current view wants (known-empty ones excluded)
    int leavesResident = 0;    ///< of those, how many are resident at the wanted resolution
    int emptyLeaves = 0;       ///< wanted bricks skipped because the transfer function hides them
    int pendingLoads = 0;      ///< requested and not yet loaded, plus loaded and waiting for an upload
    std::uint64_t bricksLoaded = 0;
    std::uint64_t bricksUploaded = 0;
    std::uint64_t bytesUploaded = 0;
    std::uint64_t loadFailures = 0;
    std::uint64_t evictions = 0;
    double effectiveLodBias = 1.0; ///< the requested bias, raised when the view would not fit the cache
    std::vector<int> residentPerLevel;
    bool settled = true;       ///< everything the view wants is resident (or known empty) and nothing is loading
};

/// The CPU half of volume streaming: decides which bricks of a pyramid the current view needs, loads them on
/// worker threads, assigns them to slots of a fixed-size GPU cache (evicting the least recently used) and
/// maintains the page table the ray-marching shader looks bricks up in. It never touches the GPU; the
/// renderer uploads what `update()` returns and the page table's dirty slices.
///
/// How the view is satisfied: the pyramid is treated as an octree and cut where a brick's voxels are about
/// one pixel wide (nearest point of the brick to the camera), bricks outside the view or hidden by the
/// transfer function are left out, and if the cut would not fit the cache the cut is coarsened. Until a
/// wanted brick has arrived, its place shows the best resident coarser brick, the root at worst.
///
/// Page table: an RGBA8 3D grid with one texel per *level-0 brick cell*. A resident brick of level L covers
/// the 2^L cells under it; texel = (slot x, slot y, slot z, L + 1), and a = 0 means "nothing here" (empty,
/// culled or not loaded yet). The shader needs only that one lookup to find a position's data.
///
/// Thread affinity: call everything from one thread (the render thread). Only the loader threads run inside.
class MVX_VOLUME_EXPORT BrickStreamer {
public:
    [[nodiscard]] static Result<std::unique_ptr<BrickStreamer>> create(std::shared_ptr<IBrickSource> source,
                                                                        const StreamerConfig& config);
    ~BrickStreamer();
    BrickStreamer(const BrickStreamer&) = delete;
    BrickStreamer& operator=(const BrickStreamer&) = delete;

    [[nodiscard]] const BrickLayout& layout() const noexcept;
    [[nodiscard]] const BrickedVolumeInfo& info() const noexcept;
    [[nodiscard]] const StreamerConfig& config() const noexcept;
    [[nodiscard]] int slotCount() const noexcept;

    /// Advances one frame: collects finished loads, re-plans if the view changed, and returns the bricks to
    /// upload now (at most `uploadsPerUpdate`). The page table already refers to them, so upload them in the
    /// same frame, before drawing.
    [[nodiscard]] std::vector<BrickUpload> update(const StreamView& view);

    /// Level-0 brick cells per axis = page table size.
    [[nodiscard]] std::array<int, 3> pageTableDims() const noexcept;
    /// RGBA8, x fastest then y then z.
    [[nodiscard]] std::span<const std::uint8_t> pageTable() const noexcept;
    /// z slices [first, last] of the page table changed since the last call (the whole table at first).
    [[nodiscard]] std::optional<std::pair<int, int>> takeDirtySlices();

    [[nodiscard]] StreamerStats stats() const;
    /// True when no further frames are needed unless the view changes.
    [[nodiscard]] bool settled() const noexcept;

    /// Drops everything resident and pending (for example after the source changed).
    void reset();

private:
    BrickStreamer();
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace mvx
