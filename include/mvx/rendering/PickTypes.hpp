// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <any>
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>

#include <mvx/core/Handle.hpp>
#include <mvx/core/Ids.hpp>
#include <mvx/core/Math.hpp>
#include <mvx/scene/Entity.hpp>

namespace mvx {

/// What kind of surface a pick landed on.
enum class PickSurface : std::uint8_t {
    Mesh = 0,           ///< an ordinary mesh (MeshPicker)
    CsgBase,            ///< the untouched surface of a CSG base (`tool` is the paint tool when the surface is painted)
    CsgCutFace,         ///< a face created by a subtract tool inside a CSG base (`tool` is that tool)
    CsgPaintInterior,   ///< the translucent interior of a paint tool inside a CSG base (`tool` is that tool)
    Volume,             ///< a sample of a ray marched volume (DVR, MIP); detail is VolumePickDetail
    VolumeSlice,        ///< a point on an MPR / oblique slice plane; detail is VolumePickDetail
    Annotation,         ///< a visualization primitive; detail is AnnotationPickDetail
    Custom,             ///< reported by an application's renderer; detail is CustomPickDetail
    Segmentation,       ///< a label region of a 3D segmentation; detail is SegmentationPickDetail
    SegmentationSlice   ///< a label on an MPR / oblique slice plane; detail is SegmentationPickDetail
};

/// Kinds of pickable data. A query only asks the sources whose bit is set.
enum class PickTargets : std::uint32_t {
    None = 0,
    Meshes = 1u << 0,
    Csg = 1u << 1,
    Volumes = 1u << 2,
    Annotations = 1u << 3,
    Custom = 1u << 4,
    Segmentation = 1u << 5,
    /// What Engine::pick* answered before volumes and annotations were pickable; still its default.
    Geometry = Meshes | Csg | Custom,
    All = Meshes | Csg | Volumes | Annotations | Custom | Segmentation
};

[[nodiscard]] constexpr PickTargets operator|(PickTargets a, PickTargets b) noexcept
{
    return static_cast<PickTargets>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
[[nodiscard]] constexpr PickTargets operator&(PickTargets a, PickTargets b) noexcept
{
    return static_cast<PickTargets>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
}
[[nodiscard]] constexpr bool any(PickTargets t) noexcept { return t != PickTargets::None; }

/// How translucent meshes (opacity < PickQuery::opaqueThreshold) take part in picking. Picking works on geometry
/// and does not depend on the TransparencyMode used to draw it (docs/picking_system.md).
enum class PickTransparency : std::uint8_t {
    Any,          ///< every mesh with opacity > 0 is a surface; the nearest wins (the behaviour of Engine::pick)
    SkipTranslucent, ///< translucent meshes are never picked
    PreferOpaque  ///< the nearest opaque mesh wins; translucent ones are picked only when no opaque mesh is hit
};

/// Which sample of a ray through a DVR or MIP volume is the hit. Slices always report the plane intersection.
enum class VolumePickPolicy : std::uint8_t {
    Auto,               ///< OpacityThreshold for DVR, MaxIntensity for MIP
    FirstVisible,       ///< first sample whose transfer function opacity is above zero
    OpacityThreshold,   ///< first sample at which the accumulated opacity reaches opacityThreshold
    IntensityThreshold, ///< first sample whose physical value (HU for CT) is at least intensityThreshold
    MaxIntensity        ///< the sample with the largest value along the ray
};

struct VolumePickOptions {
    VolumePickPolicy policy = VolumePickPolicy::Auto;
    float opacityThreshold = 0.1f;   ///< accumulated opacity in (0, 1], OpacityThreshold
    double intensityThreshold = 0.0; ///< physical units, IntensityThreshold
};

/// Which voxel of a ray through a 3D segmentation is the hit. Slices always report the label under the pixel.
/// Labels that are hidden, not pickable or fully transparent count as background (docs/segmentation_picking.md).
enum class SegmentationPickPolicy : std::uint8_t {
    FirstVisible,  ///< the first voxel with a non-background label
    SpecificLabel, ///< the first voxel with SegmentationPickOptions::labelId
    FirstBoundary, ///< the first face between two voxels of different labels
    AllRegions     ///< one hit per run of one label along the ray, up to maxRegions and PickQuery::maxHits
};

struct SegmentationPickOptions {
    SegmentationPickPolicy policy = SegmentationPickPolicy::FirstVisible;
    std::uint32_t labelId = 0;       ///< SpecificLabel
    std::uint32_t maxRegions = 16;   ///< AllRegions: per segmentation
    bool includeTransparent = false; ///< also pick labels whose opacity is zero
    bool includeBackground = false;  ///< slices: report label 0 inside the map as a hit
    /// Fill VolumePickDetail::label of volume hits with the label of the associated segmentation.
    bool annotateVolumeHits = false;
};

/// The options of one pick, shared by every source.
struct PickQuery {
    PickTargets targets = PickTargets::All;
    /// 1: the nearest hit only. Larger: up to this many hits (at most kMaxPickHits), nearest first; meshes report
    /// one hit per entity, volumes and annotation items one hit each, CSG and custom renderers their nearest.
    std::uint32_t maxHits = 1;
    PickTransparency transparency = PickTransparency::Any;
    float opaqueThreshold = 1.0f;       ///< opacity from which a mesh counts as opaque
    VolumePickOptions volume;
    float annotationTolerancePixels = 4.0f; ///< extra screen-space radius around thin lines and small points
    SegmentationPickOptions segmentation{};

    /// The default options restricted to `t`.
    [[nodiscard]] static PickQuery forTargets(PickTargets t)
    {
        PickQuery q;
        q.targets = t;
        return q;
    }
};

inline constexpr std::uint32_t kMaxPickHits = 64;

/// Ordering class of a hit: a higher class wins regardless of depth (see pickHitBefore).
enum class PickPriority : std::uint8_t {
    Scene = 0,   ///< ordered by depth
    Overlay = 1, ///< drawn over the scene (on-top annotations, meshes without depth test)
    Gizmo = 2    ///< interaction handles
};

struct MeshPickDetail {
    MeshHandle mesh;
    std::uint32_t primitive = 0;    ///< triangle index (indices[3 * primitive] ...)
    std::uint32_t vertex = 0;       ///< vertex of that triangle nearest to the hit (world space distance)
    Vec3 barycentric;               ///< weights of the triangle's vertices, in index order
    Vec3 localPosition;             ///< mesh space
    Vec3 localNormal;               ///< mesh space unit normal (the shading normal of PickHit::normal)
    Vec3 faceNormal;                ///< world space unit normal of the flat triangle, from its winding
};

/// The segmentation label at a volume hit (SegmentationPickOptions::annotateVolumeHits).
struct VolumeLabelPick {
    Entity entity;                 ///< the segmentation entity
    LabelVolumeHandle labelVolume;
    std::uint32_t labelId = 0;     ///< 0: background, or a label that is hidden or not pickable
    std::string name{};
    Vec3 voxel;                    ///< continuous voxel coordinates in the label map
    std::array<int, 3> index{};    ///< nearest voxel of the label map
    std::uint64_t revision = 0;    ///< of the label voxels that were read
};

struct VolumePickDetail {
    VolumeHandle volume;                 ///< valid for VolumeComponent volumes
    BrickedVolumeHandle brickedVolume;   ///< valid for streamed volumes
    Vec3 patientPosition;                ///< mm
    Vec3 voxel;                          ///< continuous voxel coordinates (voxel centres are integers)
    std::array<int, 3> index{};          ///< nearest voxel
    double storedValue = 0.0;            ///< stored value of that voxel
    double value = 0.0;                  ///< storedValue * rescale slope + intercept (HU for CT)
    /// Streamed volumes: pyramid level the value was read from (0 = full resolution).
    int resolutionLevel = 0;
    VolumePickPolicy policy = VolumePickPolicy::Auto; ///< the policy that produced the hit (never Auto for DVR/MIP)
    std::optional<VolumeLabelPick> label{}; ///< only when requested and a segmentation covers the point
};

struct SegmentationPickDetail {
    LabelVolumeHandle labelVolume;
    std::uint32_t labelId = 0;
    std::uint32_t previousLabelId = 0; ///< 3D: the label the ray was in before this one (0: background)
    std::string name{};                ///< of the label; empty when the table does not list it
    Vec3f color{};
    float opacity = 1.0f;
    std::shared_ptr<const std::map<std::string, std::string>> metadata; ///< of the label; may be null
    Vec3 patientPosition;              ///< mm; in the source image's patient frame when there is one
    Vec3 voxel;                        ///< continuous voxel coordinates in the label map (centres are integers)
    std::array<int, 3> voxelIndex{};   ///< the voxel whose label this is
    std::optional<VolumeHandle> sourceVolume;              ///< the source image, when the component names one
    std::optional<Vec3> sourceVoxel;                       ///< continuous coordinates in it
    std::optional<std::array<int, 3>> sourceVoxelIndex;    ///< its nearest voxel; unset outside the image
    std::optional<double> sourceImageValue;                ///< physical value of that voxel (HU for CT)
    std::uint64_t revision = 0;        ///< of the label voxels that were picked
    std::uint64_t tableRevision = 0;   ///< of the label table that was applied
    SegmentationPickPolicy policy = SegmentationPickPolicy::FirstVisible;
};

/// What a CSG hit's surface is.
enum class CsgSurfaceClass : std::uint8_t {
    Original,      ///< the base mesh's own surface
    Cut,           ///< a face made by a subtract tool (the surface is the tool's mesh)
    Painted,       ///< the base mesh's surface inside a paint tool
    PaintInterior  ///< the translucent interior surface of a paint tool (the tool's mesh)
};

struct CsgPickDetail {
    Entity base;
    Entity tool;          ///< null when no tool is involved
    Entity surfaceOwner;  ///< the entity whose mesh the surface belongs to: base or tool
    CsgSurfaceClass surfaceClass = CsgSurfaceClass::Original;
};

/// Which part of an annotation primitive was hit.
enum class AnnotationPart : std::uint8_t {
    Stroke,       ///< a line, outline, glyph stroke or point marker; `element` is the capsule or segment index
    Surface,      ///< a filled triangle; `element` is the triangle index
    Point,        ///< a point of a point cloud; `element` is its index
    Segment,      ///< a polyline segment; `element` is its index
    GizmoHandle   ///< `element` is the value of mvx::GizmoHandle
};

struct AnnotationPickDetail {
    AnnotationPart part = AnnotationPart::Stroke;
    std::uint32_t element = 0;
    float screenDistance = 0.0f; ///< pixels between the pick position and the primitive (0 inside it)
};

struct CustomPickDetail {
    RendererId renderer;
    std::uint64_t element = 0; ///< the renderer's sub-element id
    std::any data;             ///< anything else; read it back with std::any_cast
};

using PickDetail =
    std::variant<std::monostate, MeshPickDetail, VolumePickDetail, CsgPickDetail, AnnotationPickDetail, CustomPickDetail,
                 SegmentationPickDetail>;

/// What a pick found.
///
/// Ordinary meshes: `entity` is the mesh entity, `position` its surface point, `surface == Mesh`, `normal` the
/// interpolated (shading) normal and `detail` a MeshPickDetail.
/// CSG results (docs/gpu_csg.md, "Picking"): `entity` is always the CSG **base** entity, `position` and `normal`
/// describe the visible result surface (a cut face reports a point on the cut face, not on the base surface
/// behind it) and `tool` names the tool entity that created or painted the surface.
struct PickHit {
    Entity entity;
    Vec3 position;                 ///< world space, taken from the rasterized fragment at the pixel centre
    PickSurface surface = PickSurface::Mesh;
    Entity tool{};                  ///< null unless `surface` involves a CSG tool (see PickSurface)
    Vec3 normal{};                 ///< world-space unit normal; valid when `hasNormal`
    bool hasNormal = false;        ///< mesh, CSG and volume surface hits set it
    double distance = 0.0;         ///< from the eye to `position` (orthographic: from the camera plane)
    PickPriority layer = PickPriority::Scene;
    int priority = 0;              ///< order among overlays (higher wins)
    float screenDistance = 0.0f;   ///< pixels; nonzero only for hits inside a tolerance radius
    PickDetail detail{};

    /// The detail of type D, or nullptr.
    template<class D>
    [[nodiscard]] const D* as() const noexcept
    {
        return std::get_if<D>(&detail);
    }
};

/// The result order of a multi-hit query: higher PickPriority first; among overlays higher `priority`, then
/// smaller screenDistance; then smaller distance. A mesh wins against another source at (nearly) the same depth,
/// as it is drawn first and the depth test is Less; a segmentation wins against a volume there, as it is drawn
/// over it.
[[nodiscard]] inline bool pickHitBefore(const PickHit& a, const PickHit& b) noexcept
{
    if (a.layer != b.layer)
        return a.layer > b.layer;
    if (a.layer != PickPriority::Scene) {
        if (a.priority != b.priority)
            return a.priority > b.priority;
        if (a.screenDistance != b.screenDistance)
            return a.screenDistance < b.screenDistance;
    }
    auto key = [](const PickHit& h) {
        if (h.surface == PickSurface::Mesh)
            return h.distance;
        const double bias = 1e-6 * (h.distance < 0 ? -h.distance : h.distance);
        const bool overlay = h.surface == PickSurface::Segmentation || h.surface == PickSurface::SegmentationSlice;
        return h.distance + (bias > 1e-4 ? bias : 1e-4) * (overlay ? 0.5 : 1.0);
    };
    return key(a) < key(b);
}

} // namespace mvx
