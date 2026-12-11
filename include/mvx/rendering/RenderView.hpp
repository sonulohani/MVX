// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>

#include <mvx/core/Math.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/rendering/Export.hpp>
#include <mvx/rendering/SceneRenderData.hpp>

namespace mvx {

/// Lighting inputs for built-in renderers (world space).
struct ViewLighting {
    Vec3f directionToLight{0, 0, 1};
    Vec3f color{1, 1, 1};
    bool fromScene = false;   ///< false => headlight fallback
};

/// Everything a pass/renderer needs to know about the camera and viewport.
/// Several views can be rendered from one snapshot.
/// A world-space half-space: points with `dot(normal, p) + offset >= 0` are kept.
struct ClipPlane {
    Vec3f normal{0, 0, 1};
    float offset = 0.0f;
};

struct RenderView {
    static constexpr int kMaxClipPlanes = 6;
    Entity camera;
    int width = 0;
    int height = 0;
    std::uint32_t layerMask = 0xFFFFFFFFu;
    Vec4f clearColor{0.08f, 0.09f, 0.11f, 1.0f};

    Mat4 viewMatrix;               ///< world -> camera (double)
    Mat4 projection;               ///< OpenGL-style clip, before backend correction
    Mat4f viewProjection;          ///< backendCorrection * projection * view, float, GPU ready
    Vec3 cameraPosition;
    double nearPlane = 1.0;
    double farPlane = 1000.0;
    ViewLighting lighting;
    int clipPlaneCount = 0;                       ///< entries of `clipPlanes` in use
    ClipPlane clipPlanes[kMaxClipPlanes];

    /// Builds the view for `camera` from the snapshot. `clipCorrection` is the
    /// backend's clip-space fix-up (QRhi::clipSpaceCorrMatrix()) as a column-major matrix.
    [[nodiscard]] MVX_RENDERING_EXPORT static Result<RenderView>
    fromSnapshot(const SceneRenderData& snapshot, Entity camera, int width, int height, const Mat4& clipCorrection);

    /// Depth of a world point in [0,1] between the near and far planes (for sort keys).
    [[nodiscard]] MVX_RENDERING_EXPORT double normalizedDepth(const Vec3& worldPoint) const;
};

} // namespace mvx
