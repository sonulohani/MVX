// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Visualization primitives for surgical screens. Each one is a plain component (like MeshComponent): add it to
// an entity with Scene::addComponent<T>() and change it with Scene::patchComponent<T>(). Positions are in the
// local space of the entity (patient mm for medical data); the entity's world transform places them. Hidden
// entities are not drawn; RenderLayerComponent selects the layers and RenderPropertiesComponent::renderPriority
// the drawing order (higher = later = on top). Register the extractors and the renderer with
// addAnnotations(EngineBuilder&) (mvx/annotation/Annotation.hpp).
//
//   PointViewComponent         CT landmarks                   TransformGizmoComponent  implant positioning
//   LineViewComponent          mechanical/anatomical axes     (the visual of TransformGizmo)
//   PolylineViewComponent      trajectories and contours      OrientationMarkerComponent  anatomical orientation
//   PlaneViewComponent         bone resection planes          MeasurementViewComponent  angles and distances
//   ArrowViewComponent         directions and alignment       CrosshairViewComponent    synchronized MPR navigation
//   TextViewComponent          measurements, annotations
//   PointCloudViewComponent    probe-based mapping
//   ScalarFieldViewComponent   surface distance heat maps

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <mvx/annotation/Colormap.hpp>
#include <mvx/annotation/Export.hpp>
#include <mvx/core/Math.hpp>
#include <mvx/geometry/TriangleMesh.hpp>

namespace mvx {

/// Whether nearer scene geometry hides an annotation.
enum class DepthMode : std::uint8_t {
    OnTop,  ///< always visible (landmarks, labels, guides)
    Test,   ///< hidden by meshes in front of it
};

/// Corner of the view for screen-anchored annotations.
enum class ViewCorner : std::uint8_t { TopLeft, TopRight, BottomLeft, BottomRight };

/// Straight RGBA shared by the defaults below.
namespace colors {
inline constexpr Vec4f kRed{1.0f, 0.27f, 0.22f, 1.0f};
inline constexpr Vec4f kGreen{0.30f, 0.85f, 0.35f, 1.0f};
inline constexpr Vec4f kBlue{0.30f, 0.55f, 1.0f, 1.0f};
inline constexpr Vec4f kYellow{1.0f, 0.85f, 0.15f, 1.0f};
inline constexpr Vec4f kCyan{0.20f, 0.85f, 0.95f, 1.0f};
inline constexpr Vec4f kWhite{1, 1, 1, 1};
inline constexpr Vec4f kLabelBackground{0.0f, 0.0f, 0.0f, 0.55f};
} // namespace colors

// ------------------------------------------------------------------------------------------ PointView ----

enum class PointStyle : std::uint8_t {
    Disc,    ///< filled circle
    Ring,    ///< hollow circle
    Cross,   ///< plus sign
    Target,  ///< ring with a dot in the middle
};

struct PointMarker {
    Vec3 position;
    std::string label;                 ///< drawn next to the marker when PointViewComponent::showLabels
    Vec4f color{0, 0, 0, 0};           ///< alpha 0: use PointViewComponent::color
};

/// Landmarks: markers of constant pixel size at 3D positions, each with an optional label.
struct PointViewComponent {
    std::vector<PointMarker> points;
    Vec4f color = colors::kRed;
    float sizePixels = 10.f;
    PointStyle style = PointStyle::Disc;
    float haloPixels = 1.5f;           ///< dark rim that keeps markers visible on bright surfaces; 0 = none
    bool showLabels = true;
    float labelSizePixels = 13.f;
    Vec4f labelColor = colors::kWhite;
    Vec4f labelBackground = colors::kLabelBackground;
    DepthMode depth = DepthMode::OnTop;

    void add(const Vec3& p, std::string label = {}) { points.push_back({p, std::move(label), {0, 0, 0, 0}}); }
};

// ------------------------------------------------------------------------------------------ LineView -----

/// A straight line of constant pixel width: mechanical and anatomical axes. It can be extended past its
/// end points to show an infinite axis, dashed, and carry a label at its middle.
struct LineViewComponent {
    Vec3 start, end{0, 0, 100};
    Vec4f color = colors::kYellow;
    float widthPixels = 2.f;
    float dashPixels = 0.f;            ///< dash period in pixels (half on, half off); 0 = solid
    double extendStartMm = 0, extendEndMm = 0;
    bool showEndpoints = false;
    float endpointSizePixels = 8.f;
    std::string label;
    float labelSizePixels = 13.f;
    Vec4f labelBackground = colors::kLabelBackground;
    DepthMode depth = DepthMode::OnTop;
};

// ---------------------------------------------------------------------------------------- PolylineView ---

/// A chain of segments: trajectories (drill paths, cut paths) and contours (closed).
struct PolylineViewComponent {
    std::vector<Vec3> points;
    bool closed = false;
    Vec4f color = colors::kCyan;
    float widthPixels = 2.f;
    float dashPixels = 0.f;
    bool showVertices = false;
    float vertexSizePixels = 7.f;
    bool showDirection = false;        ///< small arrow head at the end (3D cone)
    DepthMode depth = DepthMode::OnTop;
};

// ------------------------------------------------------------------------------------------ PlaneView ----

/// A rectangular plane patch: bone resection planes, slice planes. Translucent fill, border, optional grid
/// and a normal arrow. The in-plane axes follow `up` (projected into the plane) and its cross product with
/// the normal.
struct PlaneViewComponent {
    Vec3 center;
    Vec3 normal{0, 0, 1};
    Vec3 up{0, 1, 0};                  ///< hint for the plane's vertical axis; any vector not parallel to `normal`
    double width = 100, height = 100;  ///< mm along the plane's x (up x normal ... right) and up axes
    Vec4f fillColor{0.2f, 0.65f, 1.0f, 0.28f};
    Vec4f borderColor{0.3f, 0.75f, 1.0f, 1.0f};
    float borderWidthPixels = 2.f;
    int gridLines = 0;                 ///< interior lines per direction (0 = none)
    bool showNormal = true;
    double normalLengthMm = 0;         ///< 0: a quarter of the smaller side
    DepthMode depth = DepthMode::Test;
};

// ------------------------------------------------------------------------------------------ ArrowView ----

/// An arrow from `start` to `end`: a direction, an alignment error, a planned movement. The shaft has a
/// constant pixel width, the head is a lit cone.
struct ArrowViewComponent {
    Vec3 start, end{0, 0, 50};
    Vec4f color = colors::kGreen;
    float shaftWidthPixels = 3.f;
    double headLengthMm = 0;           ///< 0: 18% of the arrow length, at most 25 mm
    double headRadiusMm = 0;           ///< 0: 40% of the head length
    bool doubleEnded = false;
    std::string label;                 ///< shown at the middle
    float labelSizePixels = 13.f;
    Vec4f labelBackground = colors::kLabelBackground;
    DepthMode depth = DepthMode::OnTop;
};

// ------------------------------------------------------------------------------------------- TextView ----

enum class HAlign : std::uint8_t { Left, Center, Right };
enum class VAlign : std::uint8_t { Top, Middle, Bottom };

/// Text of constant pixel size, anchored at a 3D position (labels, annotations) or to a corner of the
/// view (HUD, patient information). Characters are ASCII 32-126 plus the degree sign (UTF-8 "°"); '\n' starts
/// a new line. The font is a built-in 5x7 vector font, so no font files are needed.
struct TextViewComponent {
    std::string text;
    Vec3 position;                     ///< anchor (screenSpace == false)
    Vec4f color = colors::kWhite;
    float sizePixels = 14.f;           ///< character height
    HAlign hAlign = HAlign::Left;
    VAlign vAlign = VAlign::Bottom;
    float offsetX = 0, offsetY = 0;    ///< extra pixels right / down from the anchor
    Vec4f background{0, 0, 0, 0};      ///< alpha > 0 draws a rounded plate behind the text
    float paddingPixels = 4.f;
    DepthMode depth = DepthMode::OnTop;

    bool screenSpace = false;          ///< anchor to a view corner instead of a 3D position
    ViewCorner corner = ViewCorner::TopLeft;
    float marginPixels = 12.f;
};

/// Width and height in pixels a text of `sizePixels` occupies (without padding).
[[nodiscard]] MVX_ANNOTATION_EXPORT std::pair<float, float> measureText(const std::string& text, float sizePixels);

// -------------------------------------------------------------------------------------- PointCloudView ----

/// Many points of constant pixel size: probe-based mapping (digitized bone surface points), registration
/// points. Colour per point, or a scalar per point mapped through a colormap, or one colour for all.
/// Append points with Scene::patchComponent; the whole cloud is re-uploaded when it changes.
struct PointCloudViewComponent {
    std::vector<Vec3f> positions;
    std::vector<float> scalars;        ///< empty, or one per position
    std::vector<Vec4f> colors;         ///< empty, or one per position (wins over scalars)
    Colormap colormap = Colormap::Jet;
    float rangeMin = 0, rangeMax = 0;  ///< scalar range; rangeMin >= rangeMax: taken from the data
    Vec4f color{0.95f, 0.85f, 0.2f, 1.f};
    float sizePixels = 4.f;
    DepthMode depth = DepthMode::Test;

    void add(const Vec3& p) { positions.push_back(toFloat(p)); }
    void clear() { positions.clear(); scalars.clear(); colors.clear(); }
};

// ------------------------------------------------------------------------------------- ScalarFieldView ----

/// A surface coloured by one scalar per vertex: distance heat maps between registered surfaces, thickness,
/// curvature. Optionally with a colour bar legend in a corner of the view.
struct ScalarFieldViewComponent {
    std::shared_ptr<const TriangleMesh> mesh;
    std::vector<float> scalars;        ///< one per vertex; NaN draws `nanColor`
    Colormap colormap = Colormap::Jet;
    float rangeMin = 0, rangeMax = 0;  ///< rangeMin >= rangeMax: taken from the finite data
    int bands = 0;                     ///< > 1 quantizes the colours into this many discrete bands
    float opacity = 1.f;               ///< < 1: translucent (alpha blended, depth tested)
    Vec4f nanColor{0.5f, 0.5f, 0.5f, 1.f};

    bool showLegend = true;
    std::string legendTitle;           ///< for example "Distance"
    std::string unit = "mm";
    ViewCorner legendCorner = ViewCorner::BottomRight;
    float legendLabelPixels = 12.f;
};

// -------------------------------------------------------------------------------------- TransformGizmo ----

enum class GizmoMode : std::uint8_t { Translate, Rotate, Scale };
enum class GizmoHandle : std::uint8_t { None, X, Y, Z, XY, XZ, YZ, Center };

/// The visual of a TransformGizmo (mvx/annotation/TransformGizmo.hpp): handles of constant pixel size at
/// `position`. The controller maintains it; applications rarely write it themselves.
struct TransformGizmoComponent {
    Vec3 position;                     ///< world space (the entity's own transform is ignored)
    Quat orientation;                  ///< world orientation of the handles
    GizmoMode mode = GizmoMode::Translate;
    float sizePixels = 110.f;          ///< length of an axis handle
    GizmoHandle hovered = GizmoHandle::None;
    GizmoHandle active = GizmoHandle::None;
};

// ------------------------------------------------------------------------------------ OrientationMarker ----

enum class AnatomicalFrame : std::uint8_t {
    LPS,   ///< +x Left, +y Posterior, +z Superior (DICOM; the default of MVX volumes)
    RAS,   ///< +x Right, +y Anterior, +z Superior
};

/// Anatomical orientation widget in a corner of the view: three axes that follow the camera, labelled
/// R/L, A/P and S/I. The world axes are taken as the patient axes of `frame`.
struct OrientationMarkerComponent {
    ViewCorner corner = ViewCorner::BottomLeft;
    float sizePixels = 110.f;
    float marginPixels = 10.f;
    AnatomicalFrame frame = AnatomicalFrame::LPS;
    bool showLetters = true;
    float letterSizePixels = 14.f;
    float axisWidthPixels = 3.f;
};

// -------------------------------------------------------------------------------------- MeasurementView ---

enum class MeasurementType : std::uint8_t {
    Distance,        ///< points[0] - points[1]
    Angle,           ///< points[0] and points[2] are on the arms, points[1] is the vertex
    PolylineLength,  ///< total length through all points
    Area,            ///< area of the planar polygon through all points
};

/// A measurement drawn on the scene: geometry (line, arc, outline) and its value as a label. The value is
/// computed from the world-space points (the entity transform applies), in mm, degrees or mm².
struct MeasurementViewComponent {
    MeasurementType type = MeasurementType::Distance;
    std::vector<Vec3> points;
    Vec4f color = colors::kYellow;
    float widthPixels = 2.f;
    int decimals = 1;
    std::string prefix;                ///< for example "HKA " in front of the value
    bool showLabel = true;
    bool showPoints = true;
    float labelSizePixels = 14.f;
    Vec4f labelBackground = colors::kLabelBackground;
    DepthMode depth = DepthMode::OnTop;
};

/// The measured value (mm, degrees or mm²) for `world` mapping the points to world space, or nullopt when
/// there are too few points (Distance 2, Angle 3, PolylineLength 2, Area 3).
[[nodiscard]] MVX_ANNOTATION_EXPORT std::optional<double> measurementValue(const MeasurementViewComponent& m,
                                                                           const Mat4& world = Mat4{});
/// The value with its unit, as drawn ("42.3 mm", "37.2 °", "812.4 mm²"); empty when there is no value.
[[nodiscard]] MVX_ANNOTATION_EXPORT std::string measurementText(const MeasurementViewComponent& m,
                                                                const Mat4& world = Mat4{});

// ------------------------------------------------------------------------------------------- CrosshairView -

/// A 3D crosshair: three axis lines through `position`, optionally spanning `boundsMin..boundsMax` only and
/// with the three slice planes outlined. Drive it from a CrosshairSync to follow MPR navigation.
struct CrosshairViewComponent {
    Vec3 position;
    bool useBounds = false;            ///< lines span the box; otherwise +-halfLengthMm around the position
    Vec3 boundsMin, boundsMax;
    double halfLengthMm = 100;
    Vec4f colorX{1.0f, 0.3f, 0.3f, 0.95f};
    Vec4f colorY{0.3f, 0.9f, 0.35f, 0.95f};
    Vec4f colorZ{0.35f, 0.55f, 1.0f, 0.95f};
    unsigned axes = 7;                 ///< bit 0..2: draw the x, y, z line
    float widthPixels = 1.5f;
    double gapMm = 0;                  ///< hole in the middle of each line
    bool showCenter = true;
    bool showPlanes = false;           ///< translucent slice planes with outlines (needs bounds)
    float planeAlpha = 0.12f;
    DepthMode depth = DepthMode::OnTop;
};

} // namespace mvx
