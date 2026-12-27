// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Render-side data and the renderer of the visualization primitives (mvx/annotation/Views.hpp).
//
//   mvx::EngineBuilder b;
//   b.addRenderer<mvx::MeshRenderer>();
//   mvx::addAnnotations(b);          // extractors for every *ViewComponent + the AnnotationRenderer
//
// Every primitive is turned into one or two AnnotationItems at extraction time. An item owns immutable,
// shared geometry (so that the incremental extraction can hand the same buffers to every frame) made of
//   * capsules  - anti-aliased round-capped segments of constant pixel width: points (zero-length), lines,
//                 outlines, dashes and the strokes of the built-in text font;
//   * surfaces  - lit or flat coloured triangles: plane patches, arrow heads, gizmo handles, heat maps.

#include <cstdint>
#include <memory>
#include <vector>

#include <mvx/annotation/Export.hpp>
#include <mvx/annotation/Views.hpp>
#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/rendering/Renderer.hpp>
#include <mvx/rendering/SceneExtractor.hpp>

namespace mvx {

/// One round-capped segment (GPU instance layout, 56 bytes). Positions are in the item's local space; `o0`/`o1`
/// are extra pixel offsets (x right, y down) added to the projected end points, which is how glyph strokes and
/// marker shapes are attached to a single 3D anchor.
struct AnnotationCapsule {
    float p0[3];
    float widthPixels;       ///< diameter
    float p1[3];
    float outlinePixels;     ///< 0: filled; > 0: only a rim of this width
    float o0[2];
    float o1[2];
    std::uint8_t rgba[4];    ///< straight alpha
    float dashPixels;        ///< 0: solid
};
static_assert(sizeof(AnnotationCapsule) == 56);

/// One surface vertex (GPU layout, 28 bytes). A zero normal means unlit.
struct AnnotationVertex {
    float position[3];
    float normal[3];
    std::uint8_t rgba[4];
};
static_assert(sizeof(AnnotationVertex) == 28);

/// The primitives from `firstCapsule` / `firstTriangle` up to the next run belong to one element of the source
/// primitive (a polyline segment, a gizmo handle, ...). Picking reports it (AnnotationPickDetail).
struct AnnotationElementRun {
    std::uint32_t firstCapsule = 0;
    std::uint32_t firstTriangle = 0;
    AnnotationPart part = AnnotationPart::Stroke;
    std::uint32_t element = 0;
};

struct AnnotationGeometry {
    std::uint64_t id = 0;                     ///< unique per geometry (GPU cache key); assigned by makeGeometry()
    std::vector<AnnotationCapsule> capsules;
    std::vector<AnnotationVertex> vertices;
    std::vector<std::uint32_t> indices;       ///< empty: `vertices` is a triangle list
    /// Sorted by first primitive; empty: each capsule is element `i` of `capsulePart`, each triangle is
    /// element `i` of AnnotationPart::Surface.
    std::vector<AnnotationElementRun> elements;
    AnnotationPart capsulePart = AnnotationPart::Stroke;
    [[nodiscard]] bool empty() const noexcept { return capsules.empty() && vertices.empty(); }
};

/// Where the geometry of an item lives.
enum class AnnotationSpace : std::uint8_t {
    World,         ///< coordinates are world space
    ScreenScaled,  ///< coordinates are relative to `anchor`; one unit is `pixelSize` pixels at the anchor's depth
    Corner,        ///< coordinates in [-1, 1] rotate with the camera; drawn in a `pixelSize` box in a view corner
    Screen,        ///< coordinates are pixels from the view corner (x right, y down, inset by `marginPixels`)
};

struct AnnotationItem {
    Entity entity;
    std::shared_ptr<const AnnotationGeometry> geometry;
    AnnotationSpace space = AnnotationSpace::World;
    Vec3f anchor;                          ///< ScreenScaled
    float pixelSize = 0;                   ///< ScreenScaled / Corner
    ViewCorner corner = ViewCorner::TopLeft;
    float marginPixels = 0;
    DepthMode depth = DepthMode::OnTop;    ///< capsules and translucent surfaces
    bool opaqueSurface = false;            ///< surfaces write depth and are drawn with the opaque meshes
    float opacity = 1.f;                   ///< multiplies the alpha of the surfaces
    int priority = 100;
    std::uint32_t layerMask = 1u;
};

/// Allocates an empty geometry with a fresh id.
[[nodiscard]] MVX_ANNOTATION_EXPORT std::shared_ptr<AnnotationGeometry> makeGeometry();

/// Extractors (use through addAnnotations(), or register individually). Each returns nullopt for an empty
/// primitive.
namespace annotation_extractors {
using Ctx = ExtractContext;
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> point(const Ctx&, const PointViewComponent&);
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> line(const Ctx&, const LineViewComponent&);
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> polyline(const Ctx&, const PolylineViewComponent&);
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> plane(const Ctx&, const PlaneViewComponent&);
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> arrow(const Ctx&, const ArrowViewComponent&);
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> text(const Ctx&, const TextViewComponent&);
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> pointCloud(const Ctx&, const PointCloudViewComponent&);
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> scalarField(const Ctx&, const ScalarFieldViewComponent&);
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> scalarFieldLegend(const Ctx&, const ScalarFieldViewComponent&);
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> gizmo(const Ctx&, const TransformGizmoComponent&);
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> orientationMarker(const Ctx&, const OrientationMarkerComponent&);
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> measurement(const Ctx&, const MeasurementViewComponent&);
MVX_ANNOTATION_EXPORT std::optional<AnnotationItem> crosshair(const Ctx&, const CrosshairViewComponent&);
} // namespace annotation_extractors

/// Draws AnnotationItems. Surfaces of opaque items (heat maps) go through the opaque queue, everything else
/// is drawn last, over the scene, in priority order.
class MVX_ANNOTATION_EXPORT AnnotationRenderer final : public IRenderer {
public:
    static constexpr RendererId kId = RendererId::fromName("mvx.annotation");

    AnnotationRenderer();
    ~AnnotationRenderer() override;

    [[nodiscard]] RendererTraits traits() const override { return {kId, "AnnotationRenderer", 30}; }
    void initialize(GraphicsContext& graphics) override;
    void prepare(const RenderScene& scene, FramePrepareContext& context) override;
    void render(RenderContext& context, const RenderQueue& queue) override;
    void releaseResources(GraphicsContext& graphics) override;
    /// GPU picking of annotations: one hit per item within PickQuery::annotationTolerancePixels of the pixel.
    [[nodiscard]] bool pickHits(const RendererPickRequest& request, RendererPickHitsCallback done) override;
    [[nodiscard]] PickTargets pickTargets() const override { return PickTargets::Annotations; }
    [[nodiscard]] std::uint64_t pickMemoryBytes() const override;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

/// Registers the extractors of all primitives and the AnnotationRenderer.
MVX_ANNOTATION_EXPORT void addAnnotations(EngineBuilder& builder);

} // namespace mvx
