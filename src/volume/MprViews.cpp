// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/volume/MprViews.hpp>

#include <algorithm>
#include <cmath>

namespace mvx {

namespace {

// Anatomical unit vectors in a patient frame.
struct Anatomy {
    Vec3 left, anterior, superior;
};
Anatomy anatomyOf(PatientFrame f)
{
    return f == PatientFrame::LPS ? Anatomy{{1, 0, 0}, {0, -1, 0}, {0, 0, 1}}
                                  : Anatomy{{-1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
}

/// Unit quaternion of the rotation whose columns are the given orthonormal, right-handed axes.
Quat quatFromAxes(const Vec3& x, const Vec3& y, const Vec3& z)
{
    const double m00 = x.x, m10 = x.y, m20 = x.z, m01 = y.x, m11 = y.y, m21 = y.z, m02 = z.x, m12 = z.y, m22 = z.z;
    const double trace = m00 + m11 + m22;
    Quat q;
    if (trace > 0) {
        const double s = std::sqrt(trace + 1.0) * 2.0;
        q = {0.25 * s, (m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s};
    } else if (m00 > m11 && m00 > m22) {
        const double s = std::sqrt(1.0 + m00 - m11 - m22) * 2.0;
        q = {(m21 - m12) / s, 0.25 * s, (m01 + m10) / s, (m02 + m20) / s};
    } else if (m11 > m22) {
        const double s = std::sqrt(1.0 + m11 - m00 - m22) * 2.0;
        q = {(m02 - m20) / s, (m01 + m10) / s, 0.25 * s, (m12 + m21) / s};
    } else {
        const double s = std::sqrt(1.0 + m22 - m00 - m11) * 2.0;
        q = {(m10 - m01) / s, (m02 + m20) / s, (m12 + m21) / s, 0.25 * s};
    }
    return normalized(q);
}

constexpr Vec4f kAxisColor[3] = {{0.2f, 0.45f, 1.0f, 0.9f}, {0.2f, 0.9f, 0.3f, 0.9f}, {1.0f, 0.25f, 0.2f, 0.9f}};

} // namespace

Result<MprViewSet> MprViewSet::create(Scene& scene, Entity placement, VolumeHandle handle,
                                      std::shared_ptr<const ImageVolume> volume, const Options& options)
{
    if (!volume)
        return makeError(ErrorCode::InvalidArgument, "null volume");
    if (!handle.isValid())
        return makeError(ErrorCode::InvalidHandle, "invalid volume handle");
    if (!scene.isValid(placement))
        return makeError(ErrorCode::InvalidEntity, "invalid placement entity");
    if (options.firstLayer > 29)
        return makeError(ErrorCode::InvalidArgument, "firstLayer must leave room for three layers");

    MprViewSet set;
    set.m_scene = &scene;
    set.m_geometry = volume->geometry();
    set.m_center = set.m_geometry.centerPatient();
    set.m_diagonal = length(set.m_geometry.extentMm());
    set.m_crosshair = set.m_center;
    set.m_showCrosshair = options.showCrosshair;
    set.m_crosshairWidth = options.crosshairWidthPixels;
    set.m_window = WindowLevel::fromRange(volume->minValue(), volume->maxValue());

    const Anatomy a = anatomyOf(set.m_geometry.frame);
    // {normal, right, up, forward}
    set.m_axes[0] = {a.superior, a.left, a.anterior, a.superior};          // axial, from the feet
    set.m_axes[1] = {a.anterior, a.left, a.superior, -a.anterior};         // coronal, from the front
    const Vec3 patientRight = -a.left;
    set.m_axes[2] = {a.left, cross(patientRight, a.superior), a.superior, patientRight}; // sagittal, from the left

    const char* names[3] = {"MPR Axial", "MPR Coronal", "MPR Sagittal"};
    for (std::size_t i = 0; i < 3; ++i) {
        MprView& v = set.m_views[i];
        v.axis = static_cast<MprAxis>(i);
        v.layerMask = 1u << (options.firstLayer + i);

        v.camera = scene.createEntity(names[i], placement);
        CameraComponent cam;
        cam.projection = CameraComponent::Projection::Orthographic;
        cam.nearPlane = 1.0;
        cam.farPlane = set.m_diagonal * 3.0 + 10.0;
        scene.addComponent<CameraComponent>(v.camera, cam);
        const AxisFrame& f = set.m_axes[i];
        Transform t;
        t.rotation = quatFromAxes(f.right, f.up, -f.forward); // a camera looks along its -Z
        t.translation = set.m_center - f.forward * set.m_diagonal;
        scene.setLocalTransform(v.camera, t);

        v.slice = scene.createEntity(names[i], placement);
        VolumeComponent vc;
        vc.volume = handle;
        vc.mode = VolumeRenderMode::Slice;
        vc.window = set.m_window;
        vc.transferFunction = TransferFunction::opaqueGrayscale();
        scene.addComponent<VolumeComponent>(v.slice, vc);
        scene.addComponent<RenderLayerComponent>(v.slice, RenderLayerComponent{v.layerMask});

        v.crosshair = scene.createEntity(names[i], placement);
        scene.addComponent<LineOverlayComponent>(v.crosshair, LineOverlayComponent{});
        scene.addComponent<RenderLayerComponent>(v.crosshair, RenderLayerComponent{v.layerMask});
    }
    set.apply();
    return set;
}

double MprViewSet::orthoHeight(std::size_t index) const { return m_diagonal * 1.05 / m_zoom[index]; }

Vec3 MprViewSet::planeCentre(std::size_t index) const
{
    // the view is centred on the volume centre moved into the plane through the crosshair
    return m_center + m_axes[index].normal * dot(m_crosshair - m_center, m_axes[index].normal);
}

void MprViewSet::apply()
{
    for (std::size_t i = 0; i < 3; ++i) {
        const MprView& v = m_views[i];
        const AxisFrame& f = m_axes[i];
        m_scene->patchComponent<VolumeComponent>(v.slice, [&](VolumeComponent& vc) {
            vc.slice = {m_crosshair, f.normal};
            vc.window = m_window;
        });
        m_scene->patchComponent<CameraComponent>(v.camera, [&](CameraComponent& c) { c.orthoHeight = orthoHeight(i); });
        m_scene->patchComponent<LineOverlayComponent>(v.crosshair, [&](LineOverlayComponent& lines) {
            lines.segments.clear();
            lines.widthPixels = m_crosshairWidth;
            if (!m_showCrosshair)
                return;
            // the intersection of each other plane with this one is a line through the crosshair
            for (std::size_t j = 0; j < 3; ++j) {
                if (j == i)
                    continue;
                const Vec3 dir = normalized(cross(f.normal, m_axes[j].normal));
                lines.segments.push_back({m_crosshair - dir * m_diagonal, m_crosshair + dir * m_diagonal, kAxisColor[j]});
            }
        });
    }
}

void MprViewSet::setCrosshair(const Vec3& patient)
{
    // clamp inside the box in voxel space (so oblique volumes clamp correctly)
    Vec3 idx = m_geometry.patientToVoxel(patient);
    idx.x = std::clamp(idx.x, -0.5, m_geometry.dims[0] - 0.5);
    idx.y = std::clamp(idx.y, -0.5, m_geometry.dims[1] - 0.5);
    idx.z = std::clamp(idx.z, -0.5, m_geometry.dims[2] - 0.5);
    m_crosshair = m_geometry.voxelToPatient(idx);
    apply();
}

void MprViewSet::scroll(MprAxis axis, double mm)
{
    setCrosshair(m_crosshair + m_axes[static_cast<std::size_t>(axis)].normal * mm);
}

void MprViewSet::setWindow(const WindowLevel& window)
{
    m_window = window;
    apply();
}

void MprViewSet::setTransferFunction(const TransferFunction& tf)
{
    for (const MprView& v : m_views)
        m_scene->patchComponent<VolumeComponent>(v.slice, [&](VolumeComponent& vc) { vc.transferFunction = tf; });
}

void MprViewSet::setCrosshairVisible(bool visible)
{
    m_showCrosshair = visible;
    apply();
}

void MprViewSet::setZoom(MprAxis axis, double zoom)
{
    m_zoom[static_cast<std::size_t>(axis)] = std::clamp(zoom, 0.05, 50.0);
    apply();
}

Vec3 MprViewSet::patientFromPixel(MprAxis axis, double px, double py, int width, int height) const
{
    const std::size_t i = static_cast<std::size_t>(axis);
    const AxisFrame& f = m_axes[i];
    const double h = orthoHeight(i), w = h * static_cast<double>(width) / static_cast<double>(height);
    const double x = ((px + 0.5) / width * 2.0 - 1.0) * w * 0.5;
    const double y = (1.0 - (py + 0.5) / height * 2.0) * h * 0.5;
    return planeCentre(i) + f.right * x + f.up * y;
}

std::array<double, 2> MprViewSet::pixelFromPatient(MprAxis axis, const Vec3& patient, int width, int height) const
{
    const std::size_t i = static_cast<std::size_t>(axis);
    const AxisFrame& f = m_axes[i];
    const double h = orthoHeight(i), w = h * static_cast<double>(width) / static_cast<double>(height);
    const Vec3 d = patient - planeCentre(i);
    const double x = dot(d, f.right) / (w * 0.5), y = dot(d, f.up) / (h * 0.5);
    return {(x + 1.0) * 0.5 * width - 0.5, (1.0 - y) * 0.5 * height - 0.5};
}

void MprViewSet::setCrosshairFromPixel(MprAxis axis, double px, double py, int width, int height)
{
    setCrosshair(patientFromPixel(axis, px, py, width, height));
}

} // namespace mvx
