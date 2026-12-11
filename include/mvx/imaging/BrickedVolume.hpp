// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

#include <mvx/core/Handle.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/imaging/Export.hpp>
#include <mvx/imaging/ImageVolume.hpp>

namespace mvx {

/// One brick of a volume pyramid. Level 0 is the full resolution; every further level halves the voxel count
/// along each axis (the same grid `ImageVolume::downsampled(2)` produces). `x`, `y`, `z` count bricks.
struct BrickKey {
    int level = 0;
    int x = 0, y = 0, z = 0;

    friend constexpr bool operator==(const BrickKey&, const BrickKey&) = default;
    /// Unique per layout; used as a hash and map key (levels < 16, bricks per axis < 2^20).
    [[nodiscard]] constexpr std::uint64_t packed() const noexcept
    {
        return (static_cast<std::uint64_t>(level) << 60) | (static_cast<std::uint64_t>(x) << 40) |
               (static_cast<std::uint64_t>(y) << 20) | static_cast<std::uint64_t>(z);
    }
};

/// Stored-value (not physical) range of some voxels.
struct StoredRange {
    double lo = 0.0, hi = 0.0;
};

/// How a volume of `dims` voxels is cut into a pyramid of cubic bricks.
///
/// A brick covers `brickSize`^3 voxels of its level, plus `kBorder` voxels on every side (clamped at the
/// volume edge) so that linear filtering across a brick edge needs no second brick. Brick payloads are
/// therefore `slotDim()`^3 voxels. The pyramid ends at the first level that fits one brick.
class MVX_IMAGING_EXPORT BrickLayout {
public:
    static constexpr int kBorder = 1;
    static constexpr int kMinBrickSize = 8;
    static constexpr int kMaxBrickSize = 254; ///< keeps a slot index within a byte of the page table

    BrickLayout() = default;
    /// Fails for non-positive dims, a brick size outside [kMinBrickSize, kMaxBrickSize] or a volume whose
    /// pyramid would exceed the key packing limits.
    [[nodiscard]] static Result<BrickLayout> create(std::array<int, 3> dims, int brickSize);

    [[nodiscard]] bool valid() const noexcept { return m_brick > 0; }
    [[nodiscard]] int brickSize() const noexcept { return m_brick; }
    /// Voxels per brick edge including the border.
    [[nodiscard]] int slotDim() const noexcept { return m_brick + 2 * kBorder; }
    [[nodiscard]] std::uint64_t slotVoxels() const noexcept
    {
        const auto s = static_cast<std::uint64_t>(slotDim());
        return s * s * s;
    }
    [[nodiscard]] int levelCount() const noexcept { return static_cast<int>(m_levels.size()); }
    [[nodiscard]] int topLevel() const noexcept { return levelCount() - 1; }
    /// Voxels of `level` along each axis: ceil(dims / 2^level).
    [[nodiscard]] std::array<int, 3> levelDims(int level) const { return m_levels[static_cast<std::size_t>(level)].dims; }
    /// Bricks of `level` along each axis.
    [[nodiscard]] std::array<int, 3> brickCounts(int level) const
    {
        return m_levels[static_cast<std::size_t>(level)].bricks;
    }
    [[nodiscard]] bool contains(const BrickKey& k) const noexcept;
    [[nodiscard]] std::uint64_t brickCount(int level) const noexcept;

private:
    struct Level {
        std::array<int, 3> dims;
        std::array<int, 3> bricks;
    };
    int m_brick = 0;
    std::vector<Level> m_levels;
};

/// What a brick source tells the renderer about the volume as a whole.
struct BrickedVolumeInfo {
    VolumeGeometry geometry;       ///< full resolution (level 0)
    VoxelType type = VoxelType::Int16;
    double rescaleSlope = 1.0;     ///< physical = stored * slope + intercept
    double rescaleIntercept = 0.0;
    double minValue = 0.0;         ///< physical value range of the data (for default windows)
    double maxValue = 1.0;
    int brickSize = 64;

    /// Size of the full-resolution voxel data in bytes.
    [[nodiscard]] std::int64_t fullBytes() const noexcept
    {
        return static_cast<std::int64_t>(geometry.voxelCount()) * static_cast<std::int64_t>(bytesPerVoxel(type));
    }
};

/// Supplies the bricks of a volume on demand. This is the extension point for out-of-core data: implement it
/// over a file, a bricked file format, a network service or a generator. `readBrick` is called from loader
/// threads, possibly several at once, and may block; everything else must be cheap and thread-safe too.
class IBrickSource {
public:
    virtual ~IBrickSource() = default;

    [[nodiscard]] virtual const BrickedVolumeInfo& info() const noexcept = 0;

    /// Writes the brick's `slotDim()`^3 voxels (x fastest) in `info().type` into `out`, which has exactly that
    /// many bytes: the brick's interior and `kBorder` voxels around it, with indices clamped to the level's
    /// edge. Level L voxels are the average of 2^L-sized blocks of the level above them.
    [[nodiscard]] virtual Result<void> readBrick(const BrickKey& key, std::span<std::byte> out) const = 0;

    /// Optional: a conservative range of the stored values the brick *and every brick below it in the
    /// pyramid* can show, known without reading the brick. It lets the streamer skip bricks that the transfer
    /// function makes invisible without ever loading them. nullopt = unknown.
    [[nodiscard]] virtual std::optional<StoredRange> brickRange(const BrickKey&) const { return std::nullopt; }
};

/// Streams bricks out of a volume that is already in memory (an ImageVolume, for example read from NRRD).
/// It saves GPU memory, not host memory: the pyramid is built once, up front. Knows every brick's range, so
/// empty space is never loaded.
class MVX_IMAGING_EXPORT ImageVolumeBrickSource final : public IBrickSource {
public:
    [[nodiscard]] static Result<std::shared_ptr<ImageVolumeBrickSource>>
    create(std::shared_ptr<const ImageVolume> volume, int brickSize = 64);
    ~ImageVolumeBrickSource() override;

    [[nodiscard]] const BrickedVolumeInfo& info() const noexcept override { return m_info; }
    [[nodiscard]] const BrickLayout& layout() const noexcept { return m_layout; }
    [[nodiscard]] Result<void> readBrick(const BrickKey& key, std::span<std::byte> out) const override;
    [[nodiscard]] std::optional<StoredRange> brickRange(const BrickKey& key) const override;

private:
    ImageVolumeBrickSource() = default;

    BrickedVolumeInfo m_info;
    BrickLayout m_layout;
    std::vector<std::shared_ptr<const ImageVolume>> m_levels;
    std::vector<std::vector<StoredRange>> m_ranges; ///< per level, per brick (x fastest)
};

/// A volume defined by a function, never stored: bricks are evaluated when read, so the volume can be far
/// larger than host memory. The function maps a position in level-0 voxel coordinates (the centre of voxel
/// (i, j, k) is at (i, j, k)) to a *stored* value; it must be thread-safe. Coarse levels average 2x2x2 taps of
/// the function per voxel, so thin features alias at distance.
class MVX_IMAGING_EXPORT FunctionBrickSource final : public IBrickSource {
public:
    using SampleFunction = std::function<double(double x, double y, double z)>;

    [[nodiscard]] static Result<std::shared_ptr<FunctionBrickSource>> create(BrickedVolumeInfo info,
                                                                              SampleFunction function);
    ~FunctionBrickSource() override;

    [[nodiscard]] const BrickedVolumeInfo& info() const noexcept override { return m_info; }
    [[nodiscard]] const BrickLayout& layout() const noexcept { return m_layout; }
    [[nodiscard]] Result<void> readBrick(const BrickKey& key, std::span<std::byte> out) const override;

private:
    FunctionBrickSource() = default;

    BrickedVolumeInfo m_info;
    BrickLayout m_layout;
    SampleFunction m_function;
};

/// Read side of a store of brick sources, as the streaming renderer sees it.
class IBrickedVolumeProvider {
public:
    virtual ~IBrickedVolumeProvider() = default;
    /// nullptr if the handle is not (or no longer) known.
    [[nodiscard]] virtual std::shared_ptr<IBrickSource> source(BrickedVolumeHandle handle) const = 0;
    /// Monotonic per-handle revision; 0 for unknown handles. A change drops the volume's cached bricks.
    [[nodiscard]] virtual std::uint64_t revision(BrickedVolumeHandle handle) const = 0;
};

/// Thread-safe store of brick sources addressed by generational handles (the streamed counterpart of
/// VolumeLibrary).
class MVX_IMAGING_EXPORT BrickedVolumeLibrary final : public IBrickedVolumeProvider {
public:
    BrickedVolumeLibrary();
    ~BrickedVolumeLibrary() override;

    [[nodiscard]] Result<BrickedVolumeHandle> add(std::shared_ptr<IBrickSource> source);
    [[nodiscard]] Result<void> update(BrickedVolumeHandle handle, std::shared_ptr<IBrickSource> source);
    [[nodiscard]] bool remove(BrickedVolumeHandle handle);
    [[nodiscard]] bool contains(BrickedVolumeHandle handle) const;
    [[nodiscard]] std::size_t size() const;

    [[nodiscard]] std::shared_ptr<IBrickSource> source(BrickedVolumeHandle handle) const override;
    [[nodiscard]] std::uint64_t revision(BrickedVolumeHandle handle) const override;

private:
    struct Slot {
        std::shared_ptr<IBrickSource> source;
        std::uint64_t revision = 0;
        std::uint32_t generation = 1;
        bool alive = false;
    };
    [[nodiscard]] const Slot* find(BrickedVolumeHandle h) const; // requires m_mutex held

    mutable std::mutex m_mutex;
    std::vector<Slot> m_slots;
    std::vector<std::uint32_t> m_free;
    std::uint32_t m_owner;
};

} // namespace mvx
