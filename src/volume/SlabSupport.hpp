// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Host-side support shared by the volume ray marchers (VolumeRenderer, StreamingVolumeRenderer): the matrix that
// turns (ndc.xy, depth) into volume texture space. See shaders/volume/volume_common.glsl.

#include <cstddef>

#include <mvx/rendering/SlabBindings.hpp>

namespace mvx {

/// Matrix (column-major floats) mapping (ndc.x, ndc.y, depth, 1) to homogeneous volume texture space:
/// worldToTex * inverse(viewProjection).
inline bool ndcToTexMatrix(const RenderView& view, const Mat4& worldToTex, float out[16])
{
    Mat4 vp;
    for (std::size_t i = 0; i < 16; ++i)
        vp.m[i] = view.viewProjection.m[i];
    const auto inv = inverse(vp);
    if (!inv)
        return false;
    const Mat4 m = worldToTex * *inv;
    for (std::size_t i = 0; i < 16; ++i)
        out[i] = static_cast<float>(m.m[i]);
    return true;
}

} // namespace mvx
