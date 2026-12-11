// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include <mvx/core/Result.hpp>
#include <mvx/imaging/ImageVolume.hpp>
#include <mvx/scene/Scene.hpp>
#include <mvx/volume/Export.hpp>
#include <mvx/volume/LineOverlay.hpp>
#include <mvx/volume/VolumeComponent.hpp>

namespace mvx {

enum class MprAxis { Axial = 0, Coronal = 1, Sagittal = 2 };

/// The entities of one MPR view. Render the view by passing `camera` to Engine::render with
/// `RenderOptions::layerMask = layerMask`.
struct MprView {
    MprAxis axis = MprAxis::Axial;
    Entity camera;
    Entity slice;        ///< VolumeComponent in Slice mode
    Entity crosshair;    ///< LineOverlayComponent with the intersections of the other two planes
    std::uint32_t layerMask = 1u;
};

/// Three synchronized orthogonal views (axial, coronal, sagittal) of one volume that share a
/// crosshair, window/level and transfer function.
///
/// The set creates, as children of a placement entity (whose transform maps patient space to
/// world), one camera, one slice entity and one crosshair overlay per view. Planes are anatomical
/// (perpendicular to the patient axes through the crosshair), not tied to the voxel grid.
/// Cameras are orthographic and look at the volume centre, in the radiological convention:
///
///  * axial:    from the feet, patient left on the image right, anterior up
///  * coronal:  from the front, patient left on the image right, superior up
///  * sagittal: from the patient's left, posterior on the image right, superior up
///
/// The engine needs the volume and line-overlay extractors and renderers. The set does not own
/// the scene: keep the Scene alive for as long as the set is used.
class MVX_VOLUME_EXPORT MprViewSet {
public:
    struct Options {
        std::uint32_t firstLayer = 8;  ///< views use layers firstLayer .. firstLayer + 2
        bool showCrosshair = true;
        float crosshairWidthPixels = 1.5f;
    };

    [[nodiscard]] static Result<MprViewSet> create(Scene& scene, Entity placement, VolumeHandle handle,
                                                   std::shared_ptr<const ImageVolume> volume, const Options& options);
    [[nodiscard]] static Result<MprViewSet> create(Scene& scene, Entity placement, VolumeHandle handle,
                                                   std::shared_ptr<const ImageVolume> volume)
    {
        return create(scene, placement, handle, std::move(volume), Options{});
    }

    [[nodiscard]] const MprView& view(MprAxis axis) const noexcept { return m_views[static_cast<std::size_t>(axis)]; }

    [[nodiscard]] Vec3 crosshair() const noexcept { return m_crosshair; }
    /// Moves the crosshair (patient mm), clamped into the volume box, and updates every view.
    void setCrosshair(const Vec3& patient);
    /// Moves the crosshair along the normal of `axis` (that view scrolls), clamped to the box.
    void scroll(MprAxis axis, double mm);

    void setWindow(const WindowLevel& window);
    [[nodiscard]] WindowLevel window() const noexcept { return m_window; }
    void setTransferFunction(const TransferFunction& tf);
    void setCrosshairVisible(bool visible);
    /// 1 shows the whole volume; larger values zoom in.
    void setZoom(MprAxis axis, double zoom);

    /// Unit normal of the plane of `axis` in patient space.
    [[nodiscard]] Vec3 normal(MprAxis axis) const noexcept { return m_axes[static_cast<std::size_t>(axis)].normal; }

    /// Patient position under a pixel of the view (top-left origin) for a viewport of the given size.
    [[nodiscard]] Vec3 patientFromPixel(MprAxis axis, double px, double py, int width, int height) const;
    /// Pixel of a patient position in the view (the inverse of patientFromPixel for in-plane points).
    [[nodiscard]] std::array<double, 2> pixelFromPatient(MprAxis axis, const Vec3& patient, int width, int height) const;
    /// Moves the crosshair to the position under a pixel of one view (the other two views follow).
    void setCrosshairFromPixel(MprAxis axis, double px, double py, int width, int height);

private:
    MprViewSet() = default;
    struct AxisFrame {
        Vec3 normal;    ///< plane normal (patient axis)
        Vec3 right, up; ///< image axes in patient space
        Vec3 forward;   ///< camera viewing direction
    };
    void apply();
    [[nodiscard]] double orthoHeight(std::size_t index) const;
    [[nodiscard]] Vec3 planeCentre(std::size_t index) const;

    Scene* m_scene = nullptr;
    VolumeGeometry m_geometry;
    std::array<MprView, 3> m_views;
    std::array<AxisFrame, 3> m_axes;
    std::array<double, 3> m_zoom{1, 1, 1};
    Vec3 m_center;       ///< volume centre (patient mm)
    double m_diagonal = 0;
    Vec3 m_crosshair;
    WindowLevel m_window = WindowLevel::softTissue();
    bool m_showCrosshair = true;
    float m_crosshairWidth = 1.5f;
};

} // namespace mvx
