// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/qtquick/OrbitCameraController.hpp>

#include <algorithm>
#include <cmath>

#include <mvx/qtquick/Session.hpp>

namespace mvx::qtquick {

namespace {
Vec3 dirFromAngles(double azimuthDeg, double elevationDeg)
{
    const double az = radians(azimuthDeg), el = radians(elevationDeg);
    return {std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el)};
}
Vec3 toVec3(const QVector3D& v) { return {v.x(), v.y(), v.z()}; }
} // namespace

OrbitCameraController::OrbitCameraController(Session& session) : QObject(&session), m_session(session) {}

void OrbitCameraController::setAzimuth(double degrees)
{
    degrees = std::remainder(degrees, 360.0);
    if (degrees == m_azimuth)
        return;
    m_azimuth = degrees;
    commit();
}

void OrbitCameraController::setElevation(double degrees)
{
    degrees = std::clamp(degrees, -kMaxElevation, kMaxElevation);
    if (degrees == m_elevation)
        return;
    m_elevation = degrees;
    commit();
}

void OrbitCameraController::setDistance(double mm)
{
    mm = std::max(mm, kMinDistance);
    if (mm == m_distance)
        return;
    m_distance = mm;
    commit();
}

void OrbitCameraController::setTarget(const QVector3D& mm)
{
    if (mm == m_target)
        return;
    m_target = mm;
    commit();
}

void OrbitCameraController::orbitBy(double dx, double dy)
{
    constexpr double kDegreesPerPixel = 0.4;
    m_azimuth = std::remainder(m_azimuth - dx * kDegreesPerPixel, 360.0);
    m_elevation = std::clamp(m_elevation + dy * kDegreesPerPixel, -kMaxElevation, kMaxElevation);
    commit();
}

void OrbitCameraController::zoomBy(double factor)
{
    if (factor <= 0.0)
        return;
    m_distance = std::max(m_distance * factor, kMinDistance);
    commit();
}

void OrbitCameraController::panBy(double dx, double dy, double viewportHeight)
{
    if (viewportHeight <= 0.0)
        return;
    const Vec3 toEye = dirFromAngles(m_azimuth, m_elevation);
    const Vec3 forward = -toEye;
    const Vec3 right = normalized(cross(forward, Vec3{0, 0, 1}));
    const Vec3 up = cross(right, forward);
    const double fov = std::max(m_session.cameraComponent().fovY, 1e-3);
    const double mmPerPixel = 2.0 * m_distance * std::tan(fov * 0.5) / viewportHeight;
    const Vec3 delta = right * (-dx * mmPerPixel) + up * (dy * mmPerPixel);
    m_target += QVector3D(float(delta.x), float(delta.y), float(delta.z));
    commit();
}

void OrbitCameraController::frame(const QVector3D& center, double radiusMm)
{
    const double fov = std::max(m_session.cameraComponent().fovY, 1e-3);
    m_target = center;
    m_distance = std::max(std::max(radiusMm, kMinDistance) / std::sin(fov * 0.5) * 1.1, kMinDistance);
    commit();
}

QVector3D OrbitCameraController::eye() const
{
    const Vec3 d = dirFromAngles(m_azimuth, m_elevation) * m_distance;
    return m_target + QVector3D(float(d.x), float(d.y), float(d.z));
}

void OrbitCameraController::apply()
{
    const Vec3 target = toVec3(m_target);
    const Vec3 eyePos = target + dirFromAngles(m_azimuth, m_elevation) * m_distance;
    const auto world = inverse(lookAt(eyePos, target, Vec3{0, 0, 1}));
    if (!world)
        return;
    if (const auto t = decompose(*world))
        m_session.scene().setLocalTransform(m_session.camera(), *t);
}

void OrbitCameraController::commit()
{
    apply();
    emit changed();
    m_session.notifyChanged();
}

} // namespace mvx::qtquick
