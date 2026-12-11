// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <algorithm>

namespace mvx {

/// Linear display mapping of physical values (for example Hounsfield units):
/// `level` is the window centre and `window` its width.
struct WindowLevel {
    double window = 400.0;
    double level = 40.0;

    [[nodiscard]] constexpr double low() const noexcept { return level - window * 0.5; }
    [[nodiscard]] constexpr double high() const noexcept { return level + window * 0.5; }
    /// Maps a physical value to 0..1 (clamped); a non-positive window maps to a hard threshold at `level`.
    [[nodiscard]] constexpr double apply(double value) const noexcept
    {
        if (window <= 0.0)
            return value >= level ? 1.0 : 0.0;
        return std::clamp((value - low()) / window, 0.0, 1.0);
    }
    [[nodiscard]] static constexpr WindowLevel fromRange(double lo, double hi) noexcept
    {
        return {hi - lo, (lo + hi) * 0.5};
    }

    // Common CT presets (Hounsfield units).
    [[nodiscard]] static constexpr WindowLevel softTissue() noexcept { return {400, 40}; }
    [[nodiscard]] static constexpr WindowLevel lung() noexcept { return {1500, -600}; }
    [[nodiscard]] static constexpr WindowLevel bone() noexcept { return {2000, 500}; }
    [[nodiscard]] static constexpr WindowLevel brain() noexcept { return {80, 40}; }

    friend constexpr bool operator==(const WindowLevel&, const WindowLevel&) = default;
};

} // namespace mvx
