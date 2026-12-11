// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/volume/StreamedVolume.hpp>

namespace mvx {

std::function<std::optional<StreamedVolumeItem>(const ExtractContext&, const StreamedVolumeComponent&)>
streamedVolumeExtractor()
{
    return [](const ExtractContext& ctx, const StreamedVolumeComponent& c) -> std::optional<StreamedVolumeItem> {
        if (!c.volume.isValid())
            return std::nullopt;
        StreamedVolumeItem item;
        item.entity = ctx.entity;
        item.volume = c.volume;
        item.world = ctx.world;
        item.mode = c.mode;
        item.window = c.window;
        item.lut = c.transferFunction.bake();
        item.opacityScale = c.opacityScale;
        item.sampleDistanceMm = c.sampleDistanceMm;
        item.shaded = c.shaded;
        item.slice = c.slice;
        if (const auto* p = ctx.scene.tryGetComponent<RenderPropertiesComponent>(ctx.entity)) {
            item.priority = p->renderPriority;
            item.opacityScale *= p->opacity;
        }
        if (const auto* l = ctx.scene.tryGetComponent<RenderLayerComponent>(ctx.entity))
            item.layerMask = l->mask;
        return item;
    };
}

} // namespace mvx
