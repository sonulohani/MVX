// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/imaging/BrickedVolume.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>

namespace mvx {

namespace {

std::atomic<std::uint32_t> g_nextOwner{1};

int ceilDiv2(int n) { return (n + 1) / 2; }

/// Calls `f` with a typed pointer to the voxels.
template<class F>
auto withVoxelType(VoxelType t, F&& f)
{
    switch (t) {
    case VoxelType::UInt8: return f(std::uint8_t{});
    case VoxelType::Int16: return f(std::int16_t{});
    case VoxelType::UInt16: return f(std::uint16_t{});
    case VoxelType::Float32: return f(float{});
    }
    return f(std::uint8_t{});
}

/// Min/max of the clamped region [lo, hi] (inclusive, per axis) of a typed voxel grid.
template<class T>
StoredRange scanRegion(const std::byte* bytes, const std::array<int, 3>& dims, const std::array<int, 3>& lo,
                       const std::array<int, 3>& hi)
{
    const T* v = reinterpret_cast<const T*>(bytes);
    T mn = std::numeric_limits<T>::max(), mx = std::numeric_limits<T>::lowest();
    for (int z = lo[2]; z <= hi[2]; ++z)
        for (int y = lo[1]; y <= hi[1]; ++y) {
            const T* row = v + (static_cast<std::size_t>(z) * dims[1] + y) * dims[0];
            const auto [a, b] = std::minmax_element(row + lo[0], row + hi[0] + 1);
            mn = std::min(mn, *a);
            mx = std::max(mx, *b);
        }
    return {static_cast<double>(mn), static_cast<double>(mx)};
}

void clampRegion(const BrickLayout& layout, const BrickKey& k, std::array<int, 3>& lo, std::array<int, 3>& hi)
{
    const auto dims = layout.levelDims(k.level);
    const int b[3] = {k.x, k.y, k.z};
    for (int a = 0; a < 3; ++a) {
        lo[static_cast<std::size_t>(a)] = std::max(b[a] * layout.brickSize() - BrickLayout::kBorder, 0);
        hi[static_cast<std::size_t>(a)] = std::min((b[a] + 1) * layout.brickSize() + BrickLayout::kBorder - 1,
                                                    dims[static_cast<std::size_t>(a)] - 1);
    }
}

} // namespace

// ------------------------------------------------------------------ layout --

Result<BrickLayout> BrickLayout::create(std::array<int, 3> dims, int brickSize)
{
    if (dims[0] < 1 || dims[1] < 1 || dims[2] < 1)
        return makeError(ErrorCode::InvalidArgument, "brick layout: volume dimensions must be positive");
    if (brickSize < kMinBrickSize || brickSize > kMaxBrickSize)
        return makeError(ErrorCode::InvalidArgument, "brick layout: brick size must be within 8..254");
    BrickLayout l;
    l.m_brick = brickSize;
    std::array<int, 3> d = dims;
    for (;;) {
        Level level;
        level.dims = d;
        bool single = true;
        for (std::size_t a = 0; a < 3; ++a) {
            level.bricks[a] = (d[a] + brickSize - 1) / brickSize;
            single = single && level.bricks[a] == 1;
        }
        if (l.m_levels.empty() && (level.bricks[0] >= (1 << 20) || level.bricks[1] >= (1 << 20) || level.bricks[2] >= (1 << 20)))
            return makeError(ErrorCode::InvalidArgument, "brick layout: too many bricks along one axis");
        l.m_levels.push_back(level);
        if (single)
            break;
        if (l.m_levels.size() >= 16)
            return makeError(ErrorCode::InvalidArgument, "brick layout: pyramid too deep, use a larger brick size");
        for (auto& n : d)
            n = ceilDiv2(n);
    }
    return l;
}

bool BrickLayout::contains(const BrickKey& k) const noexcept
{
    if (k.level < 0 || k.level >= levelCount())
        return false;
    const auto& b = m_levels[static_cast<std::size_t>(k.level)].bricks;
    return k.x >= 0 && k.y >= 0 && k.z >= 0 && k.x < b[0] && k.y < b[1] && k.z < b[2];
}

std::uint64_t BrickLayout::brickCount(int level) const noexcept
{
    const auto& b = m_levels[static_cast<std::size_t>(level)].bricks;
    return static_cast<std::uint64_t>(b[0]) * static_cast<std::uint64_t>(b[1]) * static_cast<std::uint64_t>(b[2]);
}

// ------------------------------------------------------ ImageVolume source --

ImageVolumeBrickSource::~ImageVolumeBrickSource() = default;

Result<std::shared_ptr<ImageVolumeBrickSource>> ImageVolumeBrickSource::create(std::shared_ptr<const ImageVolume> volume,
                                                                              int brickSize)
{
    if (!volume)
        return makeError(ErrorCode::InvalidArgument, "null volume");
    auto layout = BrickLayout::create(volume->geometry().dims, brickSize);
    if (!layout)
        return layout.error();

    std::shared_ptr<ImageVolumeBrickSource> s(new ImageVolumeBrickSource);
    s->m_layout = layout.value();
    s->m_info.geometry = volume->geometry();
    s->m_info.type = volume->type();
    s->m_info.rescaleSlope = volume->rescaleSlope();
    s->m_info.rescaleIntercept = volume->rescaleIntercept();
    s->m_info.minValue = volume->minValue();
    s->m_info.maxValue = volume->maxValue();
    s->m_info.brickSize = brickSize;

    s->m_levels.push_back(volume);
    for (int l = 1; l < s->m_layout.levelCount(); ++l) {
        auto ds = s->m_levels.back()->downsampled(2);
        if (!ds)
            return ds.error();
        s->m_levels.push_back(ds.value());
    }

    // Conservative ranges: a brick's own voxels (with border) united with everything below it.
    const BrickLayout& lay = s->m_layout;
    s->m_ranges.resize(static_cast<std::size_t>(lay.levelCount()));
    for (int l = 0; l < lay.levelCount(); ++l) {
        const auto counts = lay.brickCounts(l);
        auto& ranges = s->m_ranges[static_cast<std::size_t>(l)];
        ranges.resize(lay.brickCount(l));
        const ImageVolume& vol = *s->m_levels[static_cast<std::size_t>(l)];
        const auto dims = lay.levelDims(l);
        for (int z = 0; z < counts[2]; ++z)
            for (int y = 0; y < counts[1]; ++y)
                for (int x = 0; x < counts[0]; ++x) {
                    std::array<int, 3> lo, hi;
                    clampRegion(lay, {l, x, y, z}, lo, hi);
                    StoredRange r = withVoxelType(vol.type(), [&](auto tag) {
                        return scanRegion<decltype(tag)>(vol.bytes().data(), dims, lo, hi);
                    });
                    if (l > 0) { // unite with the (up to eight) children
                        const auto below = lay.brickCounts(l - 1);
                        for (int dz = 0; dz < 2; ++dz)
                            for (int dy = 0; dy < 2; ++dy)
                                for (int dx = 0; dx < 2; ++dx) {
                                    const int cx = 2 * x + dx, cy = 2 * y + dy, cz = 2 * z + dz;
                                    if (cx >= below[0] || cy >= below[1] || cz >= below[2])
                                        continue;
                                    const StoredRange& c = s->m_ranges[static_cast<std::size_t>(l - 1)]
                                                                      [(static_cast<std::size_t>(cz) * below[1] + cy) * below[0] + cx];
                                    r.lo = std::min(r.lo, c.lo);
                                    r.hi = std::max(r.hi, c.hi);
                                }
                    }
                    ranges[(static_cast<std::size_t>(z) * counts[1] + y) * counts[0] + x] = r;
                }
    }
    return s;
}

Result<void> ImageVolumeBrickSource::readBrick(const BrickKey& key, std::span<std::byte> out) const
{
    if (!m_layout.contains(key))
        return makeError(ErrorCode::InvalidArgument, "brick key outside the layout");
    const std::size_t bpv = bytesPerVoxel(m_info.type);
    const int S = m_layout.slotDim();
    if (out.size() != m_layout.slotVoxels() * bpv)
        return makeError(ErrorCode::InvalidArgument, "brick buffer has the wrong size");

    const ImageVolume& vol = *m_levels[static_cast<std::size_t>(key.level)];
    const auto dims = m_layout.levelDims(key.level);
    const std::byte* src = vol.bytes().data();
    const int origin[3] = {key.x * m_layout.brickSize() - BrickLayout::kBorder,
                           key.y * m_layout.brickSize() - BrickLayout::kBorder,
                           key.z * m_layout.brickSize() - BrickLayout::kBorder};
    std::vector<int> xs(static_cast<std::size_t>(S));
    for (int i = 0; i < S; ++i)
        xs[static_cast<std::size_t>(i)] = std::clamp(origin[0] + i, 0, dims[0] - 1);

    std::byte* dst = out.data();
    for (int k = 0; k < S; ++k) {
        const int sz = std::clamp(origin[2] + k, 0, dims[2] - 1);
        for (int j = 0; j < S; ++j) {
            const int sy = std::clamp(origin[1] + j, 0, dims[1] - 1);
            const std::byte* row = src + (static_cast<std::size_t>(sz) * dims[1] + sy) * dims[0] * bpv;
            for (int i = 0; i < S; ++i, dst += bpv)
                std::memcpy(dst, row + static_cast<std::size_t>(xs[static_cast<std::size_t>(i)]) * bpv, bpv);
        }
    }
    return {};
}

std::optional<StoredRange> ImageVolumeBrickSource::brickRange(const BrickKey& key) const
{
    if (!m_layout.contains(key))
        return std::nullopt;
    const auto counts = m_layout.brickCounts(key.level);
    return m_ranges[static_cast<std::size_t>(key.level)]
                   [(static_cast<std::size_t>(key.z) * counts[1] + key.y) * counts[0] + key.x];
}

// ----------------------------------------------------------- function source --

FunctionBrickSource::~FunctionBrickSource() = default;

Result<std::shared_ptr<FunctionBrickSource>> FunctionBrickSource::create(BrickedVolumeInfo info, SampleFunction function)
{
    if (!function)
        return makeError(ErrorCode::InvalidArgument, "null sample function");
    if (auto v = info.geometry.validate(std::numeric_limits<std::uint64_t>::max()); !v)
        return v.error();
    auto layout = BrickLayout::create(info.geometry.dims, info.brickSize);
    if (!layout)
        return layout.error();
    std::shared_ptr<FunctionBrickSource> s(new FunctionBrickSource);
    s->m_info = std::move(info);
    s->m_layout = layout.value();
    s->m_function = std::move(function);
    return s;
}

Result<void> FunctionBrickSource::readBrick(const BrickKey& key, std::span<std::byte> out) const
{
    if (!m_layout.contains(key))
        return makeError(ErrorCode::InvalidArgument, "brick key outside the layout");
    const std::size_t bpv = bytesPerVoxel(m_info.type);
    const int S = m_layout.slotDim();
    if (out.size() != m_layout.slotVoxels() * bpv)
        return makeError(ErrorCode::InvalidArgument, "brick buffer has the wrong size");

    const auto dims = m_layout.levelDims(key.level);
    const double scale = std::ldexp(1.0, key.level); // level-0 voxels per voxel of this level
    const int origin[3] = {key.x * m_layout.brickSize() - BrickLayout::kBorder,
                           key.y * m_layout.brickSize() - BrickLayout::kBorder,
                           key.z * m_layout.brickSize() - BrickLayout::kBorder};
    const double tap = key.level == 0 ? 0.0 : 0.25 * scale;
    const int taps = key.level == 0 ? 1 : 2;

    auto store = [&](std::byte* p, double v) {
        withVoxelType(m_info.type, [&](auto tag) {
            using T = decltype(tag);
            T t;
            if constexpr (std::is_floating_point_v<T>) {
                t = static_cast<T>(v);
            } else {
                t = static_cast<T>(std::clamp(std::llround(v), static_cast<long long>(std::numeric_limits<T>::lowest()),
                                              static_cast<long long>(std::numeric_limits<T>::max())));
            }
            std::memcpy(p, &t, sizeof(T));
            return 0;
        });
    };

    std::byte* dst = out.data();
    for (int k = 0; k < S; ++k) {
        const int vz = std::clamp(origin[2] + k, 0, dims[2] - 1);
        for (int j = 0; j < S; ++j) {
            const int vy = std::clamp(origin[1] + j, 0, dims[1] - 1);
            for (int i = 0; i < S; ++i, dst += bpv) {
                const int vx = std::clamp(origin[0] + i, 0, dims[0] - 1);
                const double cx = (vx + 0.5) * scale - 0.5, cy = (vy + 0.5) * scale - 0.5, cz = (vz + 0.5) * scale - 0.5;
                double sum = 0.0;
                for (int tz = 0; tz < taps; ++tz)
                    for (int ty = 0; ty < taps; ++ty)
                        for (int tx = 0; tx < taps; ++tx)
                            sum += m_function(cx + (tx ? tap : -tap), cy + (ty ? tap : -tap), cz + (tz ? tap : -tap));
                store(dst, sum / (taps * taps * taps));
            }
        }
    }
    return {};
}

// ------------------------------------------------------------------ library --

BrickedVolumeLibrary::BrickedVolumeLibrary() : m_owner(g_nextOwner.fetch_add(1)) {}
BrickedVolumeLibrary::~BrickedVolumeLibrary() = default;

const BrickedVolumeLibrary::Slot* BrickedVolumeLibrary::find(BrickedVolumeHandle h) const
{
    if (!h.isValid() || h.owner != m_owner || h.index >= m_slots.size())
        return nullptr;
    const Slot& s = m_slots[h.index];
    return (s.alive && s.generation == h.generation) ? &s : nullptr;
}

Result<BrickedVolumeHandle> BrickedVolumeLibrary::add(std::shared_ptr<IBrickSource> source)
{
    if (!source)
        return makeError(ErrorCode::InvalidArgument, "null brick source");
    std::lock_guard lock(m_mutex);
    std::uint32_t index;
    if (!m_free.empty()) {
        index = m_free.back();
        m_free.pop_back();
    } else {
        index = static_cast<std::uint32_t>(m_slots.size());
        m_slots.emplace_back();
    }
    Slot& s = m_slots[index];
    s.source = std::move(source);
    s.revision = 1;
    s.alive = true;
    return BrickedVolumeHandle{index, s.generation, m_owner};
}

Result<void> BrickedVolumeLibrary::update(BrickedVolumeHandle handle, std::shared_ptr<IBrickSource> source)
{
    if (!source)
        return makeError(ErrorCode::InvalidArgument, "null brick source");
    std::lock_guard lock(m_mutex);
    if (!find(handle))
        return makeError(ErrorCode::InvalidHandle, "unknown or stale volume handle");
    Slot& s = m_slots[handle.index];
    s.source = std::move(source);
    ++s.revision;
    return {};
}

bool BrickedVolumeLibrary::remove(BrickedVolumeHandle handle)
{
    std::lock_guard lock(m_mutex);
    if (!find(handle))
        return false;
    Slot& s = m_slots[handle.index];
    s.source.reset();
    s.alive = false;
    ++s.generation;
    m_free.push_back(handle.index);
    return true;
}

bool BrickedVolumeLibrary::contains(BrickedVolumeHandle handle) const
{
    std::lock_guard lock(m_mutex);
    return find(handle) != nullptr;
}

std::size_t BrickedVolumeLibrary::size() const
{
    std::lock_guard lock(m_mutex);
    return m_slots.size() - m_free.size();
}

std::shared_ptr<IBrickSource> BrickedVolumeLibrary::source(BrickedVolumeHandle handle) const
{
    std::lock_guard lock(m_mutex);
    const Slot* s = find(handle);
    return s ? s->source : nullptr;
}

std::uint64_t BrickedVolumeLibrary::revision(BrickedVolumeHandle handle) const
{
    std::lock_guard lock(m_mutex);
    const Slot* s = find(handle);
    return s ? s->revision : 0;
}

} // namespace mvx
