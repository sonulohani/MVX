// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include <mvx/rendering/Renderer.hpp>
#include <mvx/rendering/SceneExtractor.hpp>
#include <mvx/volume/Export.hpp>

namespace mvx {

/// One line segment in the local space of its entity (patient mm for medical overlays).
struct LineSegment {
    Vec3 a, b;
    Vec4f color{1, 1, 0, 1};  ///< straight (non-premultiplied) RGBA
};

/// Screen-space-width line segments drawn over the scene: crosshairs, ruler lines, measurement
/// polylines, planning guides. No depth test; drawn after meshes and volumes of the same layer.
struct LineOverlayComponent {
    std::vector<LineSegment> segments;
    float widthPixels = 1.5f;

    /// Appends the segments of a polyline through `points` (closed adds the last-to-first segment).
    void addPolyline(const std::vector<Vec3>& points, const Vec4f& color, bool closed = false)
    {
        for (std::size_t i = 1; i < points.size(); ++i)
            segments.push_back({points[i - 1], points[i], color});
        if (closed && points.size() > 2)
            segments.push_back({points.back(), points.front(), color});
    }
};

/// Render-side description of one overlay: segments already in world space.
struct LineOverlayItem {
    struct Segment {
        Vec3f a, b;
        Vec4f color;
    };
    Entity entity;
    std::vector<Segment> segments;
    float widthPixels = 1.5f;
    int priority = 100;          ///< above volumes and meshes of the same layer by default
    std::uint32_t layerMask = 1u;
};

/// Extractor for `EngineBuilder::addExtractor<LineOverlayComponent, LineOverlayItem>()`.
/// Empty overlays are skipped. RenderPropertiesComponent::renderPriority overrides the priority
/// when present, RenderLayerComponent selects the layer.
[[nodiscard]] MVX_VOLUME_EXPORT std::function<std::optional<LineOverlayItem>(const ExtractContext&, const LineOverlayComponent&)>
lineOverlayExtractor();

/// Draws LineOverlayItems as screen-space quads (one instanced draw per overlay).
///
///   builder.addExtractor<LineOverlayComponent, LineOverlayItem>(lineOverlayExtractor())
///          .addRenderer(std::make_unique<LineOverlayRenderer>());
class MVX_VOLUME_EXPORT LineOverlayRenderer final : public IRenderer {
public:
    static constexpr RendererId kId = RendererId::fromName("mvx.lineoverlay");

    LineOverlayRenderer();
    ~LineOverlayRenderer() override;

    [[nodiscard]] RendererTraits traits() const override { return {kId, "LineOverlayRenderer", 20}; }
    void initialize(GraphicsContext& graphics) override;
    void prepare(const RenderScene& scene, FramePrepareContext& context) override;
    void render(RenderContext& context, const RenderQueue& queue) override;
    void releaseResources(GraphicsContext& graphics) override;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace mvx
