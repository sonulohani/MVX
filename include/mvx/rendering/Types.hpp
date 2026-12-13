// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>

namespace mvx {

/// Render queue category. Built-ins plus application-defined ones.
struct RenderCategory {
    std::uint32_t value = 0;

    static constexpr std::uint32_t kMaxCategories = 64;
    static constexpr RenderCategory custom(std::uint32_t n) { return RenderCategory{16 + n}; }
    friend constexpr bool operator==(RenderCategory, RenderCategory) = default;
};
namespace categories {
inline constexpr RenderCategory Opaque{0};
inline constexpr RenderCategory Transparent{1};
inline constexpr RenderCategory Volume{2};
inline constexpr RenderCategory Overlay{3};
inline constexpr RenderCategory Picking{4};
/// Transparent geometry drawn with weighted blended OIT (see OitAccumulatePass).
inline constexpr RenderCategory OitTransparent{5};
/// Transparent geometry drawn with depth peeling (see DepthPeelPass).
inline constexpr RenderCategory Peeled{6};
/// GPU CSG (mvx::Csg): fragment collection, then the resolve of opaque and of translucent stacks.
inline constexpr RenderCategory CsgCollect{7};
inline constexpr RenderCategory CsgResolveOpaque{8};
inline constexpr RenderCategory CsgResolveBlend{9};
/// Depth-bounded translucent contributors (volumes, CSG results) while depth peeling is active: drawn once per slab
/// between two peel layers (see docs/unified_transparency.md). Renderers should use
/// FramePrepareContext::submitTranslucent() instead of naming this category.
inline constexpr RenderCategory Slab{10};
/// Screen-space annotations (line overlays, crosshairs): drawn after every translucent contributor in every
/// transparency mode, interleaved by sort key, without depth test.
inline constexpr RenderCategory Annotation{11};
} // namespace categories

enum class LoadOp { Clear, Load };

/// How translucent geometry is combined. The chosen mode applies to every renderer (meshes, volumes, CSG results);
/// see docs/unified_transparency.md.
enum class TransparencyMode {
    Sorted,          ///< one back-to-front queue of objects (exact for non-intersecting objects, order dependent)
    WeightedBlended, ///< weighted blended OIT: order independent, approximate; single-sampled targets only
    DepthPeeling,    ///< exact per pixel for up to RenderConfig::depthPeelLayers mesh layers; volumes and CSG results
                     ///< are integrated between the layers; single-sampled targets only
};

/// Per-frame information handed to passes (conditional execution, animation).
struct FrameInfo {
    std::uint64_t frameIndex = 0;
    double timeSeconds = 0.0;
    std::uint32_t viewIndex = 0;
};

} // namespace mvx
