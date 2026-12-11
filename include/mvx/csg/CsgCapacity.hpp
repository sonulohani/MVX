// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <algorithm>
#include <cstdint>

#include <mvx/csg/CsgComponent.hpp>

namespace mvx {

/// What the renderer will actually allocate for a view of a given size.
struct CsgCapacity {
    bool ok = false;               ///< false when even one fragment per pixel does not fit the cap
    int fragmentsPerPixel = 0;     ///< effective (<= requested)
    int maxLayers = 0;             ///< effective: min(requested, kMaxResultSurfaces)
    std::uint64_t storageBytes = 0;
    bool reduced = false;          ///< fragmentsPerPixel or maxLayers was lowered
};

/// Clamps the settings to their ranges, reduces fragmentsPerPixel until records plus counters fit `capBytes`
/// (default 256 MiB), and limits the layers to the per-pixel result cap.
[[nodiscard]] inline CsgCapacity csgPlanCapacity(int width, int height, int requestedFragments, int requestedLayers,
                                                 std::uint64_t capBytes = csg::kFragmentStorageCapBytes)
{
    CsgCapacity c;
    const int fpp = std::clamp(requestedFragments, csg::kMinFragmentsPerPixel, csg::kMaxFragmentsPerPixel);
    const int layers = std::clamp(requestedLayers, csg::kMinLayers, csg::kMaxLayers);
    c.maxLayers = std::min(layers, csg::kMaxResultSurfaces);
    c.reduced = c.maxLayers != requestedLayers;
    const std::uint64_t pixels = static_cast<std::uint64_t>(std::max(width, 0)) * static_cast<std::uint64_t>(std::max(height, 0));
    if (pixels == 0)
        return c;
    const std::uint64_t perPixel = capBytes / pixels;
    if (perPixel < csg::kPixelCounterBytes + csg::kFragmentRecordBytes)
        return c;
    const auto fit = static_cast<std::uint64_t>((perPixel - csg::kPixelCounterBytes) / csg::kFragmentRecordBytes);
    c.fragmentsPerPixel = static_cast<int>(std::min<std::uint64_t>(static_cast<std::uint64_t>(fpp), fit));
    c.reduced = c.reduced || c.fragmentsPerPixel != requestedFragments;
    c.storageBytes = pixels * (csg::kPixelCounterBytes + static_cast<std::uint64_t>(c.fragmentsPerPixel) * csg::kFragmentRecordBytes);
    c.ok = true;
    return c;
}

} // namespace mvx
