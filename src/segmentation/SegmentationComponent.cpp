// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/segmentation/SegmentationComponent.hpp>
#include <mvx/segmentation/SegmentationMpr.hpp>

namespace mvx {

std::function<std::optional<SegmentationItem>(const ExtractContext&, const SegmentationComponent&)> segmentationExtractor()
{
    return [](const ExtractContext& ctx, const SegmentationComponent& c) -> std::optional<SegmentationItem> {
        if (!c.labels.isValid())
            return std::nullopt;
        SegmentationItem item;
        item.entity = ctx.entity;
        item.labels = c.labels;
        item.sourceVolume = c.sourceVolume;
        item.world = ctx.world;
        item.mode = c.mode;
        item.style = c.style;
        item.slice = c.slice;
        item.opacity = c.opacity;
        item.boundaryWidthPixels = c.boundaryWidthPixels;
        item.highlightedLabel = c.highlightedLabel;
        item.shaded = c.shaded;
        if (const auto* p = ctx.scene.tryGetComponent<RenderPropertiesComponent>(ctx.entity)) {
            item.priority = p->renderPriority;
            item.opacity *= p->opacity;
        }
        if (const auto* l = ctx.scene.tryGetComponent<RenderLayerComponent>(ctx.entity))
            item.layerMask = l->mask;
        return item;
    };
}

Result<SegmentationMprOverlay> SegmentationMprOverlay::create(Scene& scene, Entity placement, const MprViewSet& views,
                                                              const SegmentationComponent& component)
{
    if (!component.labels.isValid())
        return makeError(ErrorCode::InvalidHandle, "invalid label volume handle");
    if (!scene.isValid(placement))
        return makeError(ErrorCode::InvalidEntity, "invalid placement entity");
    SegmentationMprOverlay o;
    o.m_scene = &scene;
    for (std::size_t i = 0; i < 3; ++i) {
        const MprView& v = views.view(static_cast<MprAxis>(i));
        o.m_entities[i] = scene.createEntity("MPR segmentation", placement);
        SegmentationComponent c = component;
        c.mode = SegmentationViewMode::Slice;
        scene.addComponent<SegmentationComponent>(o.m_entities[i], c);
        scene.addComponent<RenderLayerComponent>(o.m_entities[i], RenderLayerComponent{v.layerMask});
    }
    o.sync(views);
    return o;
}

void SegmentationMprOverlay::sync(const MprViewSet& views)
{
    for (std::size_t i = 0; i < 3; ++i)
        m_scene->patchComponent<SegmentationComponent>(m_entities[i], [&](SegmentationComponent& c) {
            c.slice = {views.crosshair(), views.normal(static_cast<MprAxis>(i))};
        });
}

void SegmentationMprOverlay::edit(const std::function<void(SegmentationComponent&)>& edit)
{
    for (const Entity e : m_entities)
        m_scene->patchComponent<SegmentationComponent>(e, edit);
}

} // namespace mvx
