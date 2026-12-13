// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/scene/OrbitCamera.hpp>

#include <algorithm>
#include <cmath>

#include <mvx/scene/Scene.hpp>

namespace mvx {

namespace {
Vec3 dirFromAngles(double azimuthDeg, double elevationDeg)
{
    const double az = radians(azimuthDeg), el = radians(elevationDeg);
    return {std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el)};
}
} // namespace

void OrbitCamera::setAzimuth(double degrees) { m_azimuth = std::remainder(degrees, 360.0); }
void OrbitCamera::setElevation(double degrees) { m_elevation = std::clamp(degrees, -kMaxElevation, kMaxElevation); }
void OrbitCamera::setDistance(double mm) { m_distance = std::max(mm, kMinDistance); }

void OrbitCamera::orbitBy(double dx, double dy)
{
    constexpr double kDegreesPerPixel = 0.4;
    m_azimuth = std::remainder(m_azimuth - dx * kDegreesPerPixel, 360.0);
    m_elevation = std::clamp(m_elevation + dy * kDegreesPerPixel, -kMaxElevation, kMaxElevation);
}

void OrbitCamera::zoomBy(double factor)
{
    if (factor > 0.0)
        m_distance = std::max(m_distance * factor, kMinDistance);
}

void OrbitCamera::panBy(double dx, double dy, double viewportHeight, double fovY)
{
    if (viewportHeight <= 0.0)
        return;
    const Vec3 toEye = dirFromAngles(m_azimuth, m_elevation);
    const Vec3 forward = -toEye;
    const Vec3 right = normalized(cross(forward, Vec3{0, 0, 1}));
    const Vec3 up = cross(right, forward);
    const double mmPerPixel = 2.0 * m_distance * std::tan(std::max(fovY, 1e-3) * 0.5) / viewportHeight;
    m_target = m_target + right * (-dx * mmPerPixel) + up * (dy * mmPerPixel);
}

void OrbitCamera::frame(const Vec3& center, double radiusMm, double fovY)
{
    m_target = center;
    m_distance = std::max(std::max(radiusMm, kMinDistance) / std::sin(std::max(fovY, 1e-3) * 0.5) * 1.1, kMinDistance);
}

Vec3 OrbitCamera::eye() const { return m_target + dirFromAngles(m_azimuth, m_elevation) * m_distance; }

Mat4 OrbitCamera::cameraToWorld() const
{
    const auto world = inverse(lookAt(eye(), m_target, Vec3{0, 0, 1}));
    return world ? *world : Mat4{};
}

bool OrbitCamera::apply(Scene& scene, Entity camera) const
{
    const auto world = inverse(lookAt(eye(), m_target, Vec3{0, 0, 1}));
    if (!world)
        return false;
    const auto t = decompose(*world);
    return t && scene.setLocalTransform(camera, *t);
}

} // namespace mvx
