// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

#include <mvx/rendering/Types.hpp>

namespace mvx {

/// One schedulable draw. `payload` is opaque to the queue: the renderer that
/// submitted the entry uses it to find its own per-draw record.
struct RenderQueueEntry {
    std::uint64_t sortKey = 0;
    std::uint32_t renderer = 0;  ///< index of the submitting renderer (set by the engine)
    std::uint32_t payload = 0;
};

/// Sorted list of renderable work for one category.
class RenderQueue {
public:
    void add(const RenderQueueEntry& e) { m_entries.push_back(e); }
    void clear() { m_entries.clear(); }
    /// Stable ascending sort by key; equal keys keep submission order.
    void sort()
    {
        std::stable_sort(m_entries.begin(), m_entries.end(),
                         [](const RenderQueueEntry& a, const RenderQueueEntry& b) { return a.sortKey < b.sortKey; });
    }
    [[nodiscard]] const std::vector<RenderQueueEntry>& entries() const noexcept { return m_entries; }
    [[nodiscard]] bool empty() const noexcept { return m_entries.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return m_entries.size(); }

    /// The subsequence submitted by one renderer, order preserved.
    [[nodiscard]] RenderQueue forRenderer(std::uint32_t renderer) const
    {
        RenderQueue q;
        for (const auto& e : m_entries)
            if (e.renderer == renderer)
                q.m_entries.push_back(e);
        return q;
    }

private:
    std::vector<RenderQueueEntry> m_entries;
};

class RenderQueueSet {
public:
    [[nodiscard]] RenderQueue& queue(RenderCategory c) { return m_queues[c.value % RenderCategory::kMaxCategories]; }
    [[nodiscard]] const RenderQueue& queue(RenderCategory c) const
    {
        return m_queues[c.value % RenderCategory::kMaxCategories];
    }
    void clear()
    {
        for (auto& q : m_queues)
            q.clear();
    }
    void sortAll()
    {
        for (auto& q : m_queues)
            q.sort();
    }

private:
    std::array<RenderQueue, RenderCategory::kMaxCategories> m_queues;
};

/// Sort-key builders so custom renderers can sort consistently with built-ins.
///
/// Opaque layout (most significant first):
///   layer:8 | priority:8 | pipeline:16 | material:16 | depth:16   (front to back)
namespace sortkey {

[[nodiscard]] constexpr std::uint64_t quantizeDepth01(double depth01) noexcept
{
    const double d = depth01 < 0 ? 0 : (depth01 > 1 ? 1 : depth01);
    return static_cast<std::uint64_t>(d * 65535.0);
}

[[nodiscard]] constexpr std::uint64_t opaque(std::uint32_t layer, int priority, std::uint32_t pipeline,
                                             std::uint32_t material, double depth01) noexcept
{
    const int p = priority < -128 ? -128 : (priority > 127 ? 127 : priority);
    return (static_cast<std::uint64_t>(layer & 0xFFu) << 56) |
           (static_cast<std::uint64_t>(p + 128) << 48) |
           (static_cast<std::uint64_t>(pipeline & 0xFFFFu) << 32) |
           (static_cast<std::uint64_t>(material & 0xFFFFu) << 16) | quantizeDepth01(depth01);
}

/// Transparent layout: layer:8 | priority:8 | reserved:16 | depth(back to front):16 ... in the low bits.
[[nodiscard]] constexpr std::uint64_t transparent(std::uint32_t layer, int priority, double depth01) noexcept
{
    const int p = priority < -128 ? -128 : (priority > 127 ? 127 : priority);
    return (static_cast<std::uint64_t>(layer & 0xFFu) << 56) |
           (static_cast<std::uint64_t>(p + 128) << 48) | (65535u - quantizeDepth01(depth01));
}

} // namespace sortkey
} // namespace mvx
