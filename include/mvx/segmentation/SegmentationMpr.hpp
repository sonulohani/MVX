// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <array>
#include <functional>

#include <mvx/core/Result.hpp>
#include <mvx/scene/Scene.hpp>
#include <mvx/segmentation/Export.hpp>
#include <mvx/segmentation/SegmentationComponent.hpp>
#include <mvx/volume/MprViews.hpp>

namespace mvx {

/// A segmentation overlay on the three views of an MprViewSet: one slice entity per view, on that view's layer.
/// Set `component.sourceVolume` to the volume the views show, so both are in the same patient frame. Call sync()
/// after moving the crosshair. The Scene must outlive the object.
class MVX_SEGMENTATION_EXPORT SegmentationMprOverlay {
public:
    [[nodiscard]] static Result<SegmentationMprOverlay> create(Scene& scene, Entity placement, const MprViewSet& views,
                                                               const SegmentationComponent& component);

    /// Moves every overlay to the plane of its view.
    void sync(const MprViewSet& views);
    /// Applies `edit` to the component of every view (style, opacity, highlighted label ...).
    void edit(const std::function<void(SegmentationComponent&)>& edit);

    [[nodiscard]] Entity entity(MprAxis axis) const noexcept { return m_entities[static_cast<std::size_t>(axis)]; }

private:
    SegmentationMprOverlay() = default;
    Scene* m_scene = nullptr;
    std::array<Entity, 3> m_entities{};
};

} // namespace mvx
