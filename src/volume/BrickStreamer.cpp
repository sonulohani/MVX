// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/volume/BrickStreamer.hpp>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <limits>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace mvx {

namespace {

struct Completed {
    BrickKey key;
    bool ok = false;
    StoredRange range;
    std::vector<std::byte> data;
};

StoredRange scanAll(VoxelType type, std::span<const std::byte> bytes)
{
    auto run = [&](auto tag) {
        using T = decltype(tag);
        const T* v = reinterpret_cast<const T*>(bytes.data());
        const auto [a, b] = std::minmax_element(v, v + bytes.size() / sizeof(T));
        return StoredRange{static_cast<double>(*a), static_cast<double>(*b)};
    };
    switch (type) {
    case VoxelType::UInt8: return run(std::uint8_t{});
    case VoxelType::Int16: return run(std::int16_t{});
    case VoxelType::UInt16: return run(std::uint16_t{});
    case VoxelType::Float32: return run(float{});
    }
    return {};
}

/// Loads bricks on worker threads, nearest-first, from a queue the owner replaces wholesale every plan.
class Loader {
public:
    Loader(std::shared_ptr<IBrickSource> source, const BrickLayout& layout, int threads)
        : m_source(std::move(source)), m_bytes(layout.slotVoxels() * bytesPerVoxel(m_source->info().type))
    {
        threads = std::max(threads, 1);
        for (int i = 0; i < threads; ++i)
            m_threads.emplace_back([this] { run(); });
    }
    ~Loader()
    {
        {
            std::lock_guard lock(m_mutex);
            m_stop = true;
            m_queue.clear();
        }
        m_cv.notify_all();
        for (auto& t : m_threads)
            t.join();
    }

    /// Replaces the not-yet-started requests by `wanted` (in priority order). Returns the keys that were
    /// queued before and are neither wanted now nor already running: the caller forgets about them.
    std::vector<BrickKey> replace(const std::vector<BrickKey>& wanted)
    {
        std::vector<BrickKey> dropped;
        {
            std::lock_guard lock(m_mutex);
            std::unordered_set<std::uint64_t> keep;
            std::deque<BrickKey> next;
            for (const BrickKey& k : wanted)
                if (!m_inflight.contains(k.packed()) && keep.insert(k.packed()).second)
                    next.push_back(k);
            for (const BrickKey& k : m_queue)
                if (!keep.contains(k.packed()))
                    dropped.push_back(k);
            m_queue = std::move(next);
        }
        m_cv.notify_all();
        return dropped;
    }

    std::vector<Completed> take()
    {
        std::lock_guard lock(m_mutex);
        return std::exchange(m_done, {});
    }

    std::size_t pending() const
    {
        std::lock_guard lock(m_mutex);
        return m_queue.size() + m_inflight.size();
    }

private:
    void run()
    {
        const BrickedVolumeInfo& info = m_source->info();
        for (;;) {
            BrickKey key;
            {
                std::unique_lock lock(m_mutex);
                m_cv.wait(lock, [this] { return m_stop || !m_queue.empty(); });
                if (m_stop)
                    return;
                key = m_queue.front();
                m_queue.pop_front();
                m_inflight.insert(key.packed());
            }
            Completed c;
            c.key = key;
            c.data.resize(m_bytes);
            const Result<void> r = m_source->readBrick(key, c.data);
            c.ok = r.ok();
            if (c.ok) {
                c.range = scanAll(info.type, c.data);
                if (info.type == VoxelType::Int16) { // R16 is unsigned: bias so the texture normalises it
                    auto* p = reinterpret_cast<std::uint16_t*>(c.data.data());
                    for (std::size_t i = 0, n = c.data.size() / 2; i < n; ++i)
                        p[i] = static_cast<std::uint16_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(p[i])) + 32768);
                }
            } else {
                c.data.clear();
            }
            std::lock_guard lock(m_mutex);
            m_inflight.erase(key.packed());
            m_done.push_back(std::move(c));
        }
    }

    std::shared_ptr<IBrickSource> m_source;
    std::size_t m_bytes;
    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<BrickKey> m_queue;
    std::unordered_set<std::uint64_t> m_inflight;
    std::vector<Completed> m_done;
    std::vector<std::thread> m_threads;
    bool m_stop = false;
};

enum class State : std::uint8_t {
    Unknown,   ///< nothing known to be needed or done
    Requested, ///< queued or being read
    Loaded,    ///< read, waiting for a free slot
    Resident,  ///< in a slot
    Empty,     ///< read; its voxels are invisible under the current transfer function (not stored)
    Failed,    ///< the source could not read it
};

struct Node {
    State state = State::Unknown;
    int slot = -1;
    std::uint64_t lastUsed = 0;
    StoredRange own{};
    bool hasOwn = false;
    std::int8_t subtreeKnown = 0; ///< 0 not asked, 1 range available, -1 source has none
    StoredRange subtree{};
};

struct Leaf {
    BrickKey key;
    double distance = 0.0;
    bool forceEmpty = false; ///< the whole subtree is known to be invisible
};

struct Pending {
    BrickKey key;
    std::vector<std::byte> data;
};

} // namespace

struct BrickStreamer::Impl {
    std::shared_ptr<IBrickSource> source;
    BrickedVolumeInfo info;
    BrickLayout layout;
    StreamerConfig config;
    std::unique_ptr<Loader> loader;

    int slots = 0;
    std::array<int, 3> cells{};
    std::vector<std::uint8_t> table;
    int dirtyLo = 0, dirtyHi = -1;

    std::unordered_map<std::uint64_t, Node> nodes;
    std::vector<std::uint64_t> slotOwner; ///< packed key per slot, or kNoOwner
    std::vector<int> freeSlots;
    std::deque<Pending> ready;
    std::vector<Leaf> leaves;
    std::unordered_set<std::uint64_t> useful; ///< the cut's bricks and their parents: the only ones worth a slot
    std::uint64_t frame = 0;
    std::uint64_t fillFrame = 0;
    bool havePlan = false;
    StreamView lastView;
    double effectiveBias = 1.0;
    int maxLeaves = 1;

    std::uint64_t loaded = 0, uploaded = 0, uploadedBytes = 0, failures = 0, evictions = 0;

    static constexpr std::uint64_t kNoOwner = ~0ull;
    static constexpr double kBiasStep = 1.4; ///< how much coarser each step of the budget fit is

    // ---------------------------------------------------------------- helpers
    Node& node(const BrickKey& k) { return nodes[k.packed()]; }
    const Node* find(const BrickKey& k) const
    {
        const auto it = nodes.find(k.packed());
        return it == nodes.end() ? nullptr : &it->second;
    }
    static BrickKey parent(const BrickKey& k) { return {k.level + 1, k.x >> 1, k.y >> 1, k.z >> 1}; }
    BrickKey root() const { return {layout.topLevel(), 0, 0, 0}; }

    std::array<int, 3> slotCoords(int slot) const
    {
        const int gx = config.slotGrid[0], gy = config.slotGrid[1];
        return {slot % gx, (slot / gx) % gy, slot / (gx * gy)};
    }

    void markDirty(int z)
    {
        if (dirtyHi < dirtyLo) {
            dirtyLo = dirtyHi = z;
        } else {
            dirtyLo = std::min(dirtyLo, z);
            dirtyHi = std::max(dirtyHi, z);
        }
    }

    bool mayContribute(const StreamView& v, const StoredRange& r) const { return !v.mayContribute || v.mayContribute(r); }

    std::optional<StoredRange> subtreeRange(const BrickKey& k)
    {
        Node& n = node(k);
        if (n.subtreeKnown == 0) {
            const auto r = source->brickRange(k);
            n.subtreeKnown = r ? 1 : -1;
            if (r)
                n.subtree = *r;
        }
        return n.subtreeKnown > 0 ? std::optional<StoredRange>(n.subtree) : std::nullopt;
    }

    // ---------------------------------------------------------------- planning
    struct Frustum {
        std::array<std::array<double, 4>, 4> planes{};
        bool active = false;
    };
    static Frustum makeFrustum(const StreamView& v)
    {
        Frustum f;
        if (!v.viewProjection)
            return f;
        const auto& m = v.viewProjection->m;
        auto row = [&](int r) { return std::array<double, 4>{m[r], m[4 + r], m[8 + r], m[12 + r]}; };
        const auto r0 = row(0), r1 = row(1), r3 = row(3);
        for (int i = 0; i < 4; ++i) {
            f.planes[0][static_cast<std::size_t>(i)] = r3[static_cast<std::size_t>(i)] + r0[static_cast<std::size_t>(i)];
            f.planes[1][static_cast<std::size_t>(i)] = r3[static_cast<std::size_t>(i)] - r0[static_cast<std::size_t>(i)];
            f.planes[2][static_cast<std::size_t>(i)] = r3[static_cast<std::size_t>(i)] + r1[static_cast<std::size_t>(i)];
            f.planes[3][static_cast<std::size_t>(i)] = r3[static_cast<std::size_t>(i)] - r1[static_cast<std::size_t>(i)];
        }
        f.active = true;
        return f;
    }

    struct PlanContext {
        const StreamView* view = nullptr;
        Frustum frustum;
        double bias = 1.0;
        double voxelMm0 = 1.0;
        std::array<double, 3> dims0{};
        int nonEmpty = 0;
    };

    void traverse(const BrickKey& key, PlanContext& pc)
    {
        const StreamView& v = *pc.view;
        const double B = layout.brickSize();
        const double span = std::ldexp(B, key.level); // level-0 voxels covered per axis
        const int idx[3] = {key.x, key.y, key.z};
        Vec3 lo, hi;
        double* lop[3] = {&lo.x, &lo.y, &lo.z};
        double* hip[3] = {&hi.x, &hi.y, &hi.z};
        for (std::size_t a = 0; a < 3; ++a) {
            *lop[a] = std::min(idx[a] * span / pc.dims0[a], 1.0);
            *hip[a] = std::min((idx[a] + 1) * span / pc.dims0[a], 1.0);
        }

        // slice: skip bricks the plane misses
        if (v.slicePlaneTex) {
            const auto& pl = *v.slicePlaneTex;
            double mn = 0, mx = 0, eps = 0;
            const double n[3] = {pl[0], pl[1], pl[2]};
            for (std::size_t a = 0; a < 3; ++a) {
                mn += n[a] * (n[a] >= 0 ? *lop[a] : *hip[a]);
                mx += n[a] * (n[a] >= 0 ? *hip[a] : *lop[a]);
                eps += 2.0 * std::ldexp(1.0, key.level) * std::abs(n[a]) / pc.dims0[a];
            }
            if (pl[3] < mn - eps || pl[3] > mx + eps)
                return;
        }

        // world-space bounds and view culling
        Vec3 corners[8];
        Vec3 centre{};
        for (int c = 0; c < 8; ++c) {
            corners[c] = transformPoint(v.texToWorld, {(c & 1) ? hi.x : lo.x, (c & 2) ? hi.y : lo.y, (c & 4) ? hi.z : lo.z});
            centre = centre + corners[c];
        }
        centre = centre * (1.0 / 8.0);
        if (pc.frustum.active) {
            for (const auto& p : pc.frustum.planes) {
                bool anyInside = false;
                for (const Vec3& c : corners)
                    if (p[0] * c.x + p[1] * c.y + p[2] * c.z + p[3] >= 0.0) {
                        anyInside = true;
                        break;
                    }
                if (!anyInside)
                    return;
            }
        }

        // the whole subtree is invisible: one empty leaf covers it
        if (!v.slicePlaneTex && v.mayContribute) {
            if (const auto r = subtreeRange(key); r && !v.mayContribute(*r)) {
                leaves.push_back({key, 0.0, true});
                return;
            }
        }

        double radius = 0;
        for (const Vec3& c : corners)
            radius = std::max(radius, length(c - centre));
        const double dist = std::max(length(centre - v.cameraWorld) - radius, 0.0);
        const double pixelMm = v.perspective ? std::max(dist, 1e-6) * v.pixelScale : v.pixelScale;
        int want = 0;
        if (pc.voxelMm0 > 0 && pixelMm > 0) {
            const double ratio = pixelMm * pc.bias / pc.voxelMm0;
            want = ratio <= 1.0 ? 0 : static_cast<int>(std::floor(std::log2(ratio)));
        }
        want = std::clamp(want, 0, layout.topLevel());

        if (key.level > 0 && want < key.level) {
            const auto below = layout.brickCounts(key.level - 1);
            for (int dz = 0; dz < 2; ++dz)
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx) {
                        const BrickKey child{key.level - 1, 2 * key.x + dx, 2 * key.y + dy, 2 * key.z + dz};
                        if (child.x < below[0] && child.y < below[1] && child.z < below[2])
                            traverse(child, pc);
                    }
            return;
        }
        leaves.push_back({key, dist, false});
        Node& n = node(key);
        if (n.state == State::Empty && n.hasOwn && mayContribute(v, n.own))
            n.state = State::Unknown; // the transfer function changed: it has to be read again
        if (n.state != State::Empty && n.state != State::Failed)
            ++pc.nonEmpty;
    }

    void plan(const StreamView& v)
    {
        PlanContext pc;
        pc.view = &v;
        pc.frustum = makeFrustum(v);
        const auto d0 = layout.levelDims(0);
        for (std::size_t a = 0; a < 3; ++a)
            pc.dims0[a] = d0[a];
        // world size of one level-0 voxel (the smallest axis)
        pc.voxelMm0 = std::numeric_limits<double>::max();
        for (int a = 0; a < 3; ++a) {
            const Vec3 col{v.texToWorld.at(0, a), v.texToWorld.at(1, a), v.texToWorld.at(2, a)};
            pc.voxelMm0 = std::min(pc.voxelMm0, length(col) / pc.dims0[static_cast<std::size_t>(a)]);
        }

        double bias = std::max(v.lodBias, 1e-3);
        for (int attempt = 0; attempt < 24; ++attempt) {
            leaves.clear();
            pc.bias = bias;
            pc.nonEmpty = 0;
            traverse(root(), pc);
            if (pc.nonEmpty <= maxLeaves)
                break;
            bias *= kBiasStep;
        }
        effectiveBias = bias;

        // When the cut had to be coarsened, find out which of the bricks one notch finer are invisible: load
        // them as probes. A brick found empty costs no slot, which lets the next plan refine by that notch.
        std::vector<Leaf> probes;
        if (bias > std::max(v.lodBias, 1e-3) * 1.0001) {
            std::vector<Leaf> display = std::move(leaves);
            leaves.clear();
            pc.bias = std::max(bias / kBiasStep, std::max(v.lodBias, 1e-3));
            pc.nonEmpty = 0;
            traverse(root(), pc);
            probes = std::move(leaves);
            leaves = std::move(display);
        }
        useful.clear();
        useful.insert(root().packed());
        for (const Leaf& l : leaves) {
            useful.insert(l.key.packed());
            if (l.key.level < layout.topLevel())
                useful.insert(parent(l.key).packed());
        }

        // requests: the root, then the wanted bricks nearest first, each preceded by its parent
        std::vector<Leaf*> order;
        for (Leaf& l : leaves)
            if (!l.forceEmpty)
                order.push_back(&l);
        std::stable_sort(order.begin(), order.end(), [](const Leaf* a, const Leaf* b) { return a->distance < b->distance; });

        std::vector<BrickKey> wanted;
        std::unordered_set<std::uint64_t> seen;
        auto want = [&](const BrickKey& k) {
            const Node& n = node(k);
            if (n.state != State::Unknown || !seen.insert(k.packed()).second)
                return;
            wanted.push_back(k);
        };
        if (const auto r = subtreeRange(root()); !(r && v.mayContribute && !v.slicePlaneTex && !v.mayContribute(*r)))
            want(root());
        const std::size_t limit = static_cast<std::size_t>(slots) * 4;
        for (const Leaf* l : order) {
            if (wanted.size() >= limit)
                break;
            if (l->key.level < layout.topLevel())
                want(parent(l->key));
            want(l->key);
        }
        // probes go last: they only serve to discover emptiness
        std::vector<const Leaf*> probeOrder;
        for (const Leaf& l : probes) {
            const Node* n = find(l.key);
            if (!l.forceEmpty && (!n || (n->state == State::Unknown && !n->hasOwn)))
                probeOrder.push_back(&l);
        }
        std::stable_sort(probeOrder.begin(), probeOrder.end(), [](const Leaf* a, const Leaf* b) { return a->distance < b->distance; });
        std::size_t probeBudget = static_cast<std::size_t>(slots);
        for (const Leaf* l : probeOrder) {
            if (probeBudget == 0)
                break;
            const std::size_t before = wanted.size();
            want(l->key);
            probeBudget -= wanted.size() - before;
        }
        for (const BrickKey& k : loader->replace(wanted)) {
            Node& n = node(k);
            if (n.state == State::Requested)
                n.state = State::Unknown;
        }
        for (const BrickKey& k : wanted) {
            Node& n = node(k);
            if (n.state == State::Unknown)
                n.state = State::Requested;
        }
        // keys the loader skipped because they are already running keep their Requested state
    }

    /// Writes the page table for the current cut and marks the bricks it shows as used.
    void fill()
    {
        fillFrame = frame;
        const int top = layout.topLevel();
        for (const Leaf& leaf : leaves) {
            std::uint8_t e[4] = {0, 0, 0, 0};
            if (!leaf.forceEmpty) {
                BrickKey k = leaf.key;
                for (;;) {
                    Node* n = nodes.contains(k.packed()) ? &nodes[k.packed()] : nullptr;
                    if (n && n->state == State::Resident) {
                        const auto s = slotCoords(n->slot);
                        e[0] = static_cast<std::uint8_t>(s[0]);
                        e[1] = static_cast<std::uint8_t>(s[1]);
                        e[2] = static_cast<std::uint8_t>(s[2]);
                        e[3] = static_cast<std::uint8_t>(k.level + 1);
                        n->lastUsed = frame;
                        break;
                    }
                    if (k.level == leaf.key.level && n && (n->state == State::Empty || n->state == State::Failed))
                        break; // known invisible at the wanted resolution: do not show a coarser stand-in
                    if (k.level >= top)
                        break;
                    k = parent(k);
                }
            }
            const int L = leaf.key.level;
            const int c0[3] = {leaf.key.x << L, leaf.key.y << L, leaf.key.z << L};
            const int c1[3] = {std::min((leaf.key.x + 1) << L, cells[0]), std::min((leaf.key.y + 1) << L, cells[1]),
                               std::min((leaf.key.z + 1) << L, cells[2])};
            for (int z = c0[2]; z < c1[2]; ++z) {
                bool changed = false;
                for (int y = c0[1]; y < c1[1]; ++y) {
                    std::uint8_t* row = &table[((static_cast<std::size_t>(z) * cells[1] + y) * cells[0] + c0[0]) * 4];
                    for (int x = c0[0]; x < c1[0]; ++x, row += 4) {
                        if (std::memcmp(row, e, 4) != 0) {
                            std::memcpy(row, e, 4);
                            changed = true;
                        }
                    }
                }
                if (changed)
                    markDirty(z);
            }
        }
        if (auto it = nodes.find(root().packed()); it != nodes.end())
            it->second.lastUsed = frame; // the root is the universal fallback
    }

    // ------------------------------------------------------------------ slots
    int allocateSlot()
    {
        if (!freeSlots.empty()) {
            const int s = freeSlots.back();
            freeSlots.pop_back();
            return s;
        }
        int best = -1;
        std::uint64_t bestUsed = ~0ull;
        const std::uint64_t rootKey = root().packed();
        for (int s = 0; s < slots; ++s) {
            const std::uint64_t owner = slotOwner[static_cast<std::size_t>(s)];
            if (owner == kNoOwner || owner == rootKey)
                continue;
            const Node& n = nodes[owner];
            if (n.lastUsed >= fillFrame && havePlan)
                continue; // shown by the current page table
            if (n.lastUsed < bestUsed) {
                bestUsed = n.lastUsed;
                best = s;
            }
        }
        if (best < 0)
            return -1;
        Node& victim = nodes[slotOwner[static_cast<std::size_t>(best)]];
        victim.state = State::Unknown;
        victim.slot = -1;
        slotOwner[static_cast<std::size_t>(best)] = kNoOwner;
        ++evictions;
        return best;
    }

    void releaseAll()
    {
        nodes.clear();
        ready.clear();
        leaves.clear();
        std::fill(slotOwner.begin(), slotOwner.end(), kNoOwner);
        freeSlots.clear();
        for (int s = slots - 1; s >= 0; --s)
            freeSlots.push_back(s);
        std::fill(table.begin(), table.end(), std::uint8_t{0});
        dirtyLo = 0;
        dirtyHi = cells[2] - 1;
        havePlan = false;
    }
};

// -------------------------------------------------------------------- public --

BrickStreamer::BrickStreamer() = default;
BrickStreamer::~BrickStreamer() = default;

Result<std::unique_ptr<BrickStreamer>> BrickStreamer::create(std::shared_ptr<IBrickSource> source,
                                                              const StreamerConfig& config)
{
    if (!source)
        return makeError(ErrorCode::InvalidArgument, "null brick source");
    for (int g : config.slotGrid)
        if (g < 1 || g > 255)
            return makeError(ErrorCode::InvalidArgument, "slot grid counts must be within 1..255");
    const BrickedVolumeInfo& info = source->info();
    auto layout = BrickLayout::create(info.geometry.dims, info.brickSize);
    if (!layout)
        return layout.error();
    const auto cells = layout.value().brickCounts(0);
    for (int c : cells)
        if (c > config.maxPageTableDim)
            return makeError(ErrorCode::Unsupported, "volume needs a page table larger than the device allows; use a bigger brick size");

    std::unique_ptr<BrickStreamer> s(new BrickStreamer);
    s->d = std::make_unique<Impl>();
    Impl& d = *s->d;
    d.source = std::move(source);
    d.info = d.source->info();
    d.layout = layout.value();
    d.config = config;
    d.config.uploadsPerUpdate = std::max(config.uploadsPerUpdate, 1);
    d.slots = config.slotGrid[0] * config.slotGrid[1] * config.slotGrid[2];
    d.maxLeaves = std::max(1, d.slots - d.slots / 4 - 1);
    d.cells = cells;
    d.table.assign(static_cast<std::size_t>(cells[0]) * cells[1] * cells[2] * 4, 0);
    d.slotOwner.assign(static_cast<std::size_t>(d.slots), Impl::kNoOwner);
    for (int i = d.slots - 1; i >= 0; --i)
        d.freeSlots.push_back(i);
    d.dirtyLo = 0;
    d.dirtyHi = cells[2] - 1;
    d.loader = std::make_unique<Loader>(d.source, d.layout, config.loaderThreads);
    return s;
}

const BrickLayout& BrickStreamer::layout() const noexcept { return d->layout; }
const BrickedVolumeInfo& BrickStreamer::info() const noexcept { return d->info; }
const StreamerConfig& BrickStreamer::config() const noexcept { return d->config; }
int BrickStreamer::slotCount() const noexcept { return d->slots; }
std::array<int, 3> BrickStreamer::pageTableDims() const noexcept { return d->cells; }
std::span<const std::uint8_t> BrickStreamer::pageTable() const noexcept { return d->table; }

std::optional<std::pair<int, int>> BrickStreamer::takeDirtySlices()
{
    if (d->dirtyHi < d->dirtyLo)
        return std::nullopt;
    const std::pair<int, int> r{d->dirtyLo, d->dirtyHi};
    d->dirtyLo = 0;
    d->dirtyHi = -1;
    return r;
}

void BrickStreamer::reset()
{
    // Stale results of the old requests are discarded by the empty node table: they arrive as unknown bricks.
    (void)d->loader->replace({});
    (void)d->loader->take();
    d->releaseAll();
}

std::vector<BrickUpload> BrickStreamer::update(const StreamView& view)
{
    Impl& s = *d;
    ++s.frame;

    // 1. finished loads
    bool discoveredEmpty = false; // a brick that turned out invisible frees budget the plan may use for finer ones
    for (Completed& c : s.loader->take()) {
        Node& n = s.node(c.key);
        if (n.state != State::Requested)
            continue; // forgotten (a reset, or an eviction raced the load)
        if (!c.ok) {
            n.state = State::Failed;
            ++s.failures;
            discoveredEmpty = true;
            continue;
        }
        ++s.loaded;
        n.own = c.range;
        n.hasOwn = true;
        if (s.havePlan && !s.mayContribute(view, c.range)) {
            n.state = State::Empty;
            discoveredEmpty = true;
            continue;
        }
        n.state = State::Loaded;
        s.ready.push_back({c.key, std::move(c.data)});
    }

    // 2. re-plan when the view (or what it shows) changed
    const bool changed = !s.havePlan || discoveredEmpty || !(view.texToWorld == s.lastView.texToWorld) ||
                         view.cameraWorld != s.lastView.cameraWorld ||
                         view.viewProjection != s.lastView.viewProjection || view.perspective != s.lastView.perspective ||
                         view.pixelScale != s.lastView.pixelScale || view.lodBias != s.lastView.lodBias ||
                         view.slicePlaneTex != s.lastView.slicePlaneTex ||
                         view.visibilityRevision != s.lastView.visibilityRevision;
    if (changed) {
        s.lastView = view;
        s.plan(view);
        s.havePlan = true;
        // bricks that arrived while hidden may be visible now, and the reverse
        for (auto it = s.ready.begin(); it != s.ready.end();) {
            Node& n = s.node(it->key);
            if (n.hasOwn && !s.mayContribute(view, n.own)) {
                n.state = State::Empty;
                it = s.ready.erase(it);
            } else {
                ++it;
            }
        }
        s.fill();
    }

    // 3. give loaded bricks their slots (root first), within the per-frame budget
    std::vector<BrickUpload> out;
    const std::uint64_t rootKey = s.root().packed();
    std::stable_partition(s.ready.begin(), s.ready.end(), [&](const Pending& p) { return p.key.packed() == rootKey; });
    while (!s.ready.empty() && static_cast<int>(out.size()) < s.config.uploadsPerUpdate) {
        Pending p = std::move(s.ready.front());
        s.ready.pop_front();
        Node& n = s.node(p.key);
        if (!s.useful.contains(p.key.packed())) { // a probe that is visible after all, but not part of the view
            n.state = State::Unknown;
            continue;
        }
        const int slot = s.allocateSlot();
        if (slot < 0) { // everything in the cache is on show: cannot place it now
            n.state = State::Unknown;
            continue;
        }
        n.state = State::Resident;
        n.slot = slot;
        n.lastUsed = s.frame;
        s.slotOwner[static_cast<std::size_t>(slot)] = p.key.packed();
        ++s.uploaded;
        s.uploadedBytes += p.data.size();
        out.push_back({slot, p.key, std::move(p.data)});
    }
    if (!out.empty())
        s.fill(); // entries now point at the new bricks (and away from evicted ones)
    return out;
}

StreamerStats BrickStreamer::stats() const
{
    const Impl& s = *d;
    StreamerStats st;
    st.slotCount = s.slots;
    st.slotsUsed = s.slots - static_cast<int>(s.freeSlots.size());
    st.pendingLoads = static_cast<int>(s.loader->pending() + s.ready.size());
    st.bricksLoaded = s.loaded;
    st.bricksUploaded = s.uploaded;
    st.bytesUploaded = s.uploadedBytes;
    st.loadFailures = s.failures;
    st.evictions = s.evictions;
    st.effectiveLodBias = s.effectiveBias;
    st.residentPerLevel.assign(static_cast<std::size_t>(s.layout.levelCount()), 0);
    for (const auto owner : s.slotOwner)
        if (owner != Impl::kNoOwner)
            ++st.residentPerLevel[static_cast<std::size_t>(owner >> 60)];
    for (const Leaf& l : s.leaves) { // live: bricks found invisible since the plan no longer count as wanted
        const Node* n = l.forceEmpty ? nullptr : s.find(l.key);
        if (l.forceEmpty || (n && (n->state == State::Empty || n->state == State::Failed))) {
            ++st.emptyLeaves;
            continue;
        }
        ++st.leaves;
        if (n && n->state == State::Resident)
            ++st.leavesResident;
    }
    st.settled = settled();
    return st;
}

bool BrickStreamer::settled() const noexcept
{
    const Impl& s = *d;
    if (!s.havePlan)
        return false;
    if (!s.ready.empty() || s.loader->pending() > 0)
        return false;
    // a result may be sitting in the loader's completed list
    for (const Leaf& l : s.leaves) {
        if (l.forceEmpty)
            continue;
        const Node* n = s.find(l.key);
        if (n && (n->state == State::Requested || n->state == State::Loaded))
            return false;
    }
    return true;
}

} // namespace mvx
