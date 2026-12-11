// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <functional>
#include <optional>

#include <mvx/rendering/SceneExtractor.hpp>
#include <mvx/volume/Export.hpp>
#include <mvx/volume/VolumeComponent.hpp>

namespace mvx {

/// Render-side description of one volume (extracted from VolumeComponent).
struct VolumeItem {
    Entity entity;
    VolumeHandle volume;
    Mat4 world;                  ///< patient space -> world
    VolumeRenderMode mode = VolumeRenderMode::Dvr;
    WindowLevel window;
    TransferFunction::Lut lut{};
    float opacityScale = 1.0f;
    double sampleDistanceMm = 0.0;
    bool shaded = false;
    SlicePlane slice;
    int priority = 0;
    std::uint32_t layerMask = 1u;
};

/// Extractor for `EngineBuilder::addExtractor<VolumeComponent, VolumeItem>()`.
/// Entities with an invalid volume handle are skipped. Layer and priority come
/// from RenderLayerComponent / RenderPropertiesComponent, and the item's
/// opacity scale is multiplied by RenderPropertiesComponent::opacity.
[[nodiscard]] MVX_VOLUME_EXPORT std::function<std::optional<VolumeItem>(const ExtractContext&, const VolumeComponent&)>
volumeExtractor();

} // namespace mvx
