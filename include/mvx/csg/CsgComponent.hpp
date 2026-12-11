// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>

namespace mvx {

/// Limits of the GPU CSG preview. They are part of the contract: the extractor enforces the operand limits and the
/// renderer the storage limits.
namespace csg {
inline constexpr int kMaxToolsPerBase = 15;
inline constexpr int kMaxBasesPerView = 8;
inline constexpr int kMaxOperandsPerView = 32;
inline constexpr int kMinLayers = 1, kMaxLayers = 32, kDefaultLayers = 4;
inline constexpr int kMinFragmentsPerPixel = 1, kMaxFragmentsPerPixel = 64, kDefaultFragmentsPerPixel = 16;
/// Result surfaces kept per pixel after resolving (nearest ones win; the rest is reported as overflow).
inline constexpr int kMaxResultSurfaces = 12;
inline constexpr std::uint32_t kFragmentRecordBytes = 16;
inline constexpr std::uint32_t kPixelCounterBytes = 4;
/// Upper bound for fragment records plus per-pixel counters of one view.
inline constexpr std::uint64_t kFragmentStorageCapBytes = 256ull * 1024 * 1024;
/// Crossings whose view depths differ by less than max(kDepthToleranceAbs, kDepthToleranceRel * depth) (mm)
/// are one event: touching surfaces do not leave slivers.
inline constexpr float kDepthToleranceAbs = 1e-3f;
inline constexpr float kDepthToleranceRel = 2e-6f;
/// Opacity at or above which a result surface hides everything behind it.
inline constexpr float kOpaqueThreshold = 0.999f;
/// Largest alpha of a paint tool's interior surface (it is always translucent).
inline constexpr float kPaintInsideMaxAlpha = 0.5f;
} // namespace csg

enum class CsgRole : std::uint8_t {
    Base,      ///< the mesh that is cut or painted
    Subtract,  ///< removes its interior from the base named by targetId
    Paint,     ///< colours the base surface inside it (targetId)
};

/// Which of a base's result surfaces are shown.
enum class CsgSurfaceMode : std::uint8_t {
    Front,         ///< nearest surface
    FrontAndBack,  ///< nearest and farthest
    All,           ///< nearest CsgSettings::maxLayers surfaces
};

/// CSG role of an entity that also has a MeshComponent (and optionally MaterialComponent /
/// RenderPropertiesComponent). Operand meshes must be closed, manifold, outward oriented and free of
/// self-intersections; see docs/gpu_csg.md.
struct CsgComponent {
    CsgRole role = CsgRole::Base;
    /// Bases: unique, non-zero. Tools: optional (0 = none); needed only to be someone's parentId.
    std::uint32_t instanceId = 0;
    /// Tools: instanceId of the base they affect (forward references are fine).
    std::uint32_t targetId = 0;
    /// Placement: instanceId of another operand whose resolved world transform is applied on top of the
    /// scene hierarchy (this operand's world = parent operand world * own scene world). 0 = none.
    /// Independent of targetId.
    std::uint32_t parentId = 0;
    CsgSurfaceMode surfaceMode = CsgSurfaceMode::Front;  ///< bases only
    bool colorCutFaces = false;  ///< Subtract: cut faces use this tool's diffuse colour instead of the base colour
    bool paintInside = false;    ///< Paint: also show the tool's interior surface inside the remaining solid
};

/// Visualizer settings, carried in the snapshot. Put it on any entity (the last one wins).
struct CsgSettingsComponent {
    int maxLayers = csg::kDefaultLayers;                  ///< 1..32 (ALL mode)
    int fragmentsPerPixel = csg::kDefaultFragmentsPerPixel;  ///< 1..64
};

} // namespace mvx
