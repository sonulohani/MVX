// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <functional>
#include <utility>
#include <vector>

#include <mvx/annotation/Export.hpp>
#include <mvx/annotation/Views.hpp>
#include <mvx/core/Math.hpp>
#include <mvx/scene/Scene.hpp>

namespace mvx {

/// Keeps one navigation point (patient mm) in step across any number of views: MPR slices, a 3D
/// CrosshairViewComponent, application UI. Every participant registers a listener; whoever moves the point
/// calls setPosition() with its own id so it is not notified about its own change.
///
///   CrosshairSync sync;
///   sync.connect([&](const Vec3& p) { mpr.setCrosshair(p); });
///   sync.connectEntity(scene, crosshairEntity);            // updates a CrosshairViewComponent
///   sync.setPosition(mpr.patientFromPixel(...));            // from a click in a slice view
///
/// Positions can be restricted to a box (setBounds), for example the volume extent.
class MVX_ANNOTATION_EXPORT CrosshairSync {
public:
    using Listener = std::function<void(const Vec3&)>;
    static constexpr int kNoSource = -1;

    /// Returns an id for disconnect() and for the `source` argument of setPosition().
    int connect(Listener listener);
    void disconnect(int id);
    /// Convenience listener that writes `position` of the entity's CrosshairViewComponent (which must exist).
    int connectEntity(Scene& scene, Entity crosshair);

    /// Moves the point (clamped to the bounds) and notifies every listener except `source`.
    void setPosition(const Vec3& patient, int source = kNoSource);
    [[nodiscard]] Vec3 position() const noexcept { return m_position; }

    void setBounds(const Vec3& min, const Vec3& max);
    void clearBounds() { m_hasBounds = false; }

private:
    struct Entry {
        int id;
        Listener fn;
    };
    std::vector<Entry> m_listeners;
    int m_nextId = 0;
    Vec3 m_position;
    Vec3 m_min, m_max;
    bool m_hasBounds = false;
};

} // namespace mvx
