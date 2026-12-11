// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <QObject>
#include <QVector3D>

#include <mvx/qtquick/Export.hpp>

namespace mvx::qtquick {

class Session;

/// Turntable camera around a target point. World is Z-up (medical convention:
/// Z points towards the head / superior). Angles are in degrees, distances in
/// millimetres. Every change writes the session camera's transform and emits
/// Session::changed().
class MVX_QTQUICK_EXPORT OrbitCameraController : public QObject {
    Q_OBJECT
    Q_PROPERTY(double azimuth READ azimuth WRITE setAzimuth NOTIFY changed)
    Q_PROPERTY(double elevation READ elevation WRITE setElevation NOTIFY changed)
    Q_PROPERTY(double distance READ distance WRITE setDistance NOTIFY changed)
    Q_PROPERTY(QVector3D target READ target WRITE setTarget NOTIFY changed)
public:
    static constexpr double kMaxElevation = 89.0;
    static constexpr double kMinDistance = 0.1;

    explicit OrbitCameraController(Session& session);

    [[nodiscard]] double azimuth() const noexcept { return m_azimuth; }
    [[nodiscard]] double elevation() const noexcept { return m_elevation; }
    [[nodiscard]] double distance() const noexcept { return m_distance; }
    [[nodiscard]] QVector3D target() const noexcept { return m_target; }

    void setAzimuth(double degrees);
    void setElevation(double degrees); ///< clamped to +-89 degrees
    void setDistance(double mm);       ///< clamped to >= 0.1
    void setTarget(const QVector3D& mm);

    /// Mouse-style input. Pixel deltas; positive dx turns the scene to the right.
    Q_INVOKABLE void orbitBy(double dxPixels, double dyPixels);
    /// factor < 1 moves closer, > 1 moves away.
    Q_INVOKABLE void zoomBy(double factor);
    /// Moves the target in the view plane; `viewportHeightPixels` sets the scale.
    Q_INVOKABLE void panBy(double dxPixels, double dyPixels, double viewportHeightPixels);
    /// Centres the target and picks a distance that fits a sphere of `radiusMm`.
    Q_INVOKABLE void frame(const QVector3D& center, double radiusMm);

    /// Camera position implied by the current parameters.
    [[nodiscard]] QVector3D eye() const;

    /// Writes the camera transform now (also done automatically on every change).
    void apply();

signals:
    void changed();

private:
    void commit();

    Session& m_session;
    double m_azimuth = -45.0;
    double m_elevation = 25.0;
    double m_distance = 400.0;
    QVector3D m_target;
};

} // namespace mvx::qtquick
