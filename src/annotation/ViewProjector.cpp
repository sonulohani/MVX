// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/annotation/ViewProjector.hpp>

#include <cmath>

namespace mvx {

ViewProjector ViewProjector::fromParts(const Mat4& cameraToWorld, const CameraComponent& camera, Size viewport)
{
    ViewProjector v;
    v.m_viewport = viewport;
    v.m_eye = transformPoint(cameraToWorld, {0, 0, 0});
    v.m_right = normalized(transformVector(cameraToWorld, {1, 0, 0}));
    v.m_up = normalized(transformVector(cameraToWorld, {0, 1, 0}));
    v.m_forward = normalized(transformVector(cameraToWorld, {0, 0, -1}));
    v.m_ortho = camera.projection == CameraComponent::Projection::Orthographic;
    v.m_tanHalfFov = std::tan(camera.fovY * 0.5);
    v.m_halfHeight = camera.orthoHeight * 0.5;
    return v;
}

std::optional<ViewProjector> ViewProjector::fromCamera(const Scene& scene, Entity camera, Size viewport)
{
    if (viewport.isEmpty())
        return std::nullopt;
    const auto* c = scene.tryGetComponent<CameraComponent>(camera);
    if (!c)
        return std::nullopt;
    return fromParts(scene.getWorldTransform(camera), *c, viewport);
}

Ray ViewProjector::ray(double px, double py) const
{
    const double w = m_viewport.width(), h = m_viewport.height();
    const double nx = 2.0 * px / w - 1.0, ny = 1.0 - 2.0 * py / h;
    const double aspect = w / h;
    if (m_ortho) {
        const Vec3 o = m_eye + m_right * (nx * m_halfHeight * aspect) + m_up * (ny * m_halfHeight);
        return {o, m_forward};
    }
    const Vec3 d = m_forward + m_right * (nx * m_tanHalfFov * aspect) + m_up * (ny * m_tanHalfFov);
    return {m_eye, normalized(d)};
}

std::optional<std::array<double, 2>> ViewProjector::project(const Vec3& p) const
{
    const Vec3 rel = p - m_eye;
    const double depth = dot(rel, m_forward);
    const double w = m_viewport.width(), h = m_viewport.height();
    const double aspect = w / h;
    double nx, ny;
    if (m_ortho) {
        nx = dot(rel, m_right) / (m_halfHeight * aspect);
        ny = dot(rel, m_up) / m_halfHeight;
    } else {
        if (depth <= 1e-6)
            return std::nullopt;
        nx = dot(rel, m_right) / (depth * m_tanHalfFov * aspect);
        ny = dot(rel, m_up) / (depth * m_tanHalfFov);
    }
    return std::array<double, 2>{(nx * 0.5 + 0.5) * w, (0.5 - ny * 0.5) * h};
}

double ViewProjector::worldUnitsPerPixel(const Vec3& p) const
{
    const double h = m_viewport.height();
    if (m_ortho)
        return 2.0 * m_halfHeight / h;
    const double depth = std::max(dot(p - m_eye, m_forward), 1e-6);
    return 2.0 * depth * m_tanHalfFov / h;
}

std::optional<double> closestParamOnLine(const Ray& line, const Ray& ray)
{
    // minimise |line.origin + t*a - (ray.origin + s*b)|
    const Vec3 a = line.direction, b = ray.direction, w0 = line.origin - ray.origin;
    const double aa = dot(a, a), ab = dot(a, b), bb = dot(b, b), aw = dot(a, w0), bw = dot(b, w0);
    const double denom = aa * bb - ab * ab;
    if (std::abs(denom) < 1e-10 * aa * bb)
        return std::nullopt;
    return (ab * bw - bb * aw) / denom;
}

std::optional<Vec3> intersectRayPlane(const Ray& ray, const Vec3& point, const Vec3& normal)
{
    const double denom = dot(normal, ray.direction);
    if (std::abs(denom) < 1e-9)
        return std::nullopt;
    const double t = dot(normal, point - ray.origin) / denom;
    if (t < 0)
        return std::nullopt;
    return ray.at(t);
}

double distancePointSegment2D(double px, double py, const std::array<double, 2>& a, const std::array<double, 2>& b)
{
    const double abx = b[0] - a[0], aby = b[1] - a[1];
    const double l2 = abx * abx + aby * aby;
    double t = l2 > 1e-12 ? ((px - a[0]) * abx + (py - a[1]) * aby) / l2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(px - (a[0] + abx * t), py - (a[1] + aby * t));
}

} // namespace mvx
