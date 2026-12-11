// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <mvx/core/Math.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/volume/Export.hpp>

namespace mvx {

struct TransferFunctionPoint {
    double position = 0.0;   ///< 0..1 across the window (see WindowLevel)
    Vec4f color{1, 1, 1, 1}; ///< rgb and opacity (per voxel step), not premultiplied
};

/// Piecewise-linear map from the windowed value (0..1) to colour and opacity.
class MVX_VOLUME_EXPORT TransferFunction {
public:
    static constexpr int kLutSize = 256;
    using Lut = std::array<std::array<std::uint8_t, 4>, kLutSize>;

    TransferFunction() = default;
    explicit TransferFunction(std::vector<TransferFunctionPoint> points) : m_points(std::move(points)) {}

    /// Black to white, opacity rising with intensity (a good default for DVR/MIP).
    [[nodiscard]] static TransferFunction grayscale();
    /// Black to white, fully opaque (for slices).
    [[nodiscard]] static TransferFunction opaqueGrayscale();
    /// Transparent below `threshold` (0..1), then a black-red-yellow-white ramp.
    [[nodiscard]] static TransferFunction heat(double threshold = 0.2);

    [[nodiscard]] const std::vector<TransferFunctionPoint>& points() const noexcept { return m_points; }
    /// At least one point, positions strictly increasing within 0..1, components within 0..1.
    [[nodiscard]] Result<void> validate() const;
    /// Samples the function at `kLutSize` positions as RGBA8. An invalid or empty
    /// function bakes to grayscale().
    [[nodiscard]] Lut bake() const;

    friend bool operator==(const TransferFunction&, const TransferFunction&) = default;

private:
    std::vector<TransferFunctionPoint> m_points;
};

} // namespace mvx
