// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <functional>
#include <optional>

#include <mvx/core/Handle.hpp>
#include <mvx/core/Math.hpp>
#include <mvx/rendering/SceneExtractor.hpp>
#include <mvx/segmentation/Export.hpp>
#include <mvx/volume/VolumeComponent.hpp>

namespace mvx {

enum class SegmentationViewMode : std::uint8_t {
    Volume, ///< 3D: the label regions along each view ray
    Slice,  ///< a single plane (axial, coronal, sagittal or oblique MPR); see SegmentationComponent::slice
};

enum class SegmentationStyle : std::uint8_t {
    Filled,   ///< label regions are filled
    Boundary, ///< slices: only the outlines of regions; 3D: one surface per region entered
};

/// Application component: draw and pick a label map. The entity's world transform maps patient space (mm) to world
/// space, exactly as for a VolumeComponent. When `sourceVolume` is set, "patient space" is that image's patient
/// frame (LPS or RAS): a label map stored in the other convention is converted, so it lines up with its image when
/// both entities have the same transform. Needs `segmentationExtractor()` and a `SegmentationRenderer`.
struct SegmentationComponent {
    LabelVolumeHandle labels;
    VolumeHandle sourceVolume;              ///< optional: the image that was segmented
    SegmentationViewMode mode = SegmentationViewMode::Volume;
    SegmentationStyle style = SegmentationStyle::Filled;
    SlicePlane slice;                       ///< SegmentationViewMode::Slice, in patient space
    float opacity = 1.0f;                   ///< multiplies every label's opacity; 0 hides the segmentation
    float boundaryWidthPixels = 1.5f;       ///< outline width on slices
    std::uint32_t highlightedLabel = 0;     ///< drawn emphasised (the selection); 0 for none
    bool shaded = true;                     ///< 3D: light the region surfaces
};

/// Render-side description of one segmentation (extracted from SegmentationComponent).
struct SegmentationItem {
    Entity entity;
    LabelVolumeHandle labels;
    VolumeHandle sourceVolume;
    Mat4 world;                             ///< patient space -> world
    SegmentationViewMode mode = SegmentationViewMode::Volume;
    SegmentationStyle style = SegmentationStyle::Filled;
    SlicePlane slice;
    float opacity = 1.0f;
    float boundaryWidthPixels = 1.5f;
    std::uint32_t highlightedLabel = 0;
    bool shaded = true;
    int priority = 0;                       ///< higher is drawn over lower
    std::uint32_t layerMask = 1u;
};

/// Extractor for `EngineBuilder::addExtractor<SegmentationComponent, SegmentationItem>()`. Layer and priority come
/// from RenderLayerComponent / RenderPropertiesComponent, and the opacity is multiplied by
/// RenderPropertiesComponent::opacity.
[[nodiscard]] MVX_SEGMENTATION_EXPORT
std::function<std::optional<SegmentationItem>(const ExtractContext&, const SegmentationComponent&)>
segmentationExtractor();

} // namespace mvx
