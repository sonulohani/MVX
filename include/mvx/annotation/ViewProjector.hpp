// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <array>
#include <optional>

#include <mvx/annotation/Export.hpp>
#include <mvx/core/Geometry2D.hpp>
#include <mvx/core/Math.hpp>
#include <mvx/scene/Scene.hpp>

namespace mvx {

struct Ray {
    Vec3 origin;
    Vec3 direction;   ///< unit length
    [[nodiscard]] Vec3 at(double t) const { return origin + direction * t; }
};

/// CPU view of a camera entity for interaction: pixel <-> world, picking rays, pixel size at a depth. It
/// mirrors what the renderer does (camera looks along its local -Z, +Y up; pixels have a top-left origin), so
/// results match the picture of a view rendered at `viewport`.
class MVX_ANNOTATION_EXPORT ViewProjector {
public:
    /// Fails (nullopt) when `camera` has no CameraComponent or the viewport is empty.
    [[nodiscard]] static std::optional<ViewProjector> fromCamera(const Scene& scene, Entity camera, Size viewport);
    /// From the pieces: camera world transform and component.
    [[nodiscard]] static ViewProjector fromParts(const Mat4& cameraToWorld, const CameraComponent& camera, Size viewport);

    [[nodiscard]] Size viewport() const noexcept { return m_viewport; }
    [[nodiscard]] Vec3 position() const noexcept { return m_eye; }
    [[nodiscard]] Vec3 forward() const noexcept { return m_forward; }
    [[nodiscard]] Vec3 right() const noexcept { return m_right; }
    [[nodiscard]] Vec3 up() const noexcept { return m_up; }
    [[nodiscard]] bool isOrthographic() const noexcept { return m_ortho; }

    /// The ray through a pixel (sub-pixel positions allowed; origin top-left).
    [[nodiscard]] Ray ray(double px, double py) const;
    /// Pixel of a world point; nullopt when it is behind the camera (perspective).
    [[nodiscard]] std::optional<std::array<double, 2>> project(const Vec3& world) const;
    /// World units covered by one pixel at `world`'s depth.
    [[nodiscard]] double worldUnitsPerPixel(const Vec3& world) const;

private:
    Size m_viewport;
    Vec3 m_eye, m_forward, m_right, m_up;
    bool m_ortho = false;
    double m_tanHalfFov = 1;   ///< perspective
    double m_halfHeight = 1;   ///< orthographic: world units from the centre to the top
};

// ---- small geometric helpers for picking and dragging --------------------------------------------------------

/// Parameter t of the point on the line (origin + t * dir) of `line` closest to `ray`; nullopt when the two
/// are (nearly) parallel.
[[nodiscard]] MVX_ANNOTATION_EXPORT std::optional<double> closestParamOnLine(const Ray& line, const Ray& ray);
/// Intersection of `ray` with the plane through `point` with `normal`; nullopt when parallel or behind the origin.
[[nodiscard]] MVX_ANNOTATION_EXPORT std::optional<Vec3> intersectRayPlane(const Ray& ray, const Vec3& point,
                                                                          const Vec3& normal);
/// Distance of pixel (px, py) from the 2D segment a-b.
[[nodiscard]] MVX_ANNOTATION_EXPORT double distancePointSegment2D(double px, double py, const std::array<double, 2>& a,
                                                                  const std::array<double, 2>& b);

} // namespace mvx
