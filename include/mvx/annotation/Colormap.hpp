// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <mvx/annotation/Export.hpp>
#include <mvx/core/Math.hpp>

namespace mvx {

/// Colour ramps for scalar data (heat maps, point clouds, legends).
enum class Colormap {
    Jet,        ///< blue - cyan - green - yellow - red (the usual surface-distance heat map)
    Viridis,    ///< perceptually uniform, colour-blind friendly
    Turbo,      ///< improved rainbow
    CoolWarm,   ///< diverging blue - white - red (signed distances: 0 sits in the middle)
    Heat,       ///< black - red - yellow - white
    Grayscale,
};

/// Colour of `t` in [0, 1] (clamped; NaN gives mid-grey). Alpha is 1.
[[nodiscard]] MVX_ANNOTATION_EXPORT Vec4f colormapColor(Colormap map, float t);

} // namespace mvx
