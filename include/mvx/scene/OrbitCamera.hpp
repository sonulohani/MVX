// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <mvx/core/Math.hpp>
#include <mvx/scene/Entity.hpp>
#include <mvx/scene/Export.hpp>

namespace mvx {

class Scene;

/// Turntable-style camera controller: azimuth/elevation/distance around a target, Z up (patient
/// coordinates). Input-agnostic: feed it pixel deltas from any windowing system (GLFW, Dear ImGui, SDL,
/// Qt ...) and call apply() to write the camera transform into the scene.
///
/// This is the same behaviour as the Qt Quick OrbitCameraController, without Qt.
class MVX_SCENE_EXPORT OrbitCamera {
public:
    static constexpr double kMaxElevation = 89.0;
    static constexpr double kMinDistance = 0.1;

    [[nodiscard]] double azimuth() const noexcept { return m_azimuth; }       ///< degrees
    [[nodiscard]] double elevation() const noexcept { return m_elevation; }   ///< degrees
    [[nodiscard]] double distance() const noexcept { return m_distance; }     ///< mm
    [[nodiscard]] Vec3 target() const noexcept { return m_target; }

    void setAzimuth(double degrees);
    void setElevation(double degrees);   ///< clamped to +-89 degrees
    void setDistance(double mm);         ///< clamped to >= 0.1
    void setTarget(const Vec3& mm) noexcept { m_target = mm; }

    /// Mouse-style input. Pixel deltas; positive dx turns the scene to the right.
    void orbitBy(double dxPixels, double dyPixels);
    /// factor < 1 moves closer, > 1 moves away.
    void zoomBy(double factor);
    /// Moves the target in the view plane; `viewportHeightPixels` and `fovY` (radians) set the scale.
    void panBy(double dxPixels, double dyPixels, double viewportHeightPixels, double fovY);
    /// Centres the target and picks a distance that fits a sphere of `radiusMm` into a camera with `fovY`.
    void frame(const Vec3& center, double radiusMm, double fovY);

    /// Camera position implied by the current parameters.
    [[nodiscard]] Vec3 eye() const;
    /// World transform of the camera (looking at the target, Z up).
    [[nodiscard]] Mat4 cameraToWorld() const;

    /// Writes the camera transform to `camera`. Returns false when the entity is invalid.
    bool apply(Scene& scene, Entity camera) const;

private:
    double m_azimuth = -45.0;
    double m_elevation = 25.0;
    double m_distance = 400.0;
    Vec3 m_target;
};

} // namespace mvx
