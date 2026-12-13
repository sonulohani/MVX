// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/annotation/CrosshairSync.hpp>

#include <algorithm>

namespace mvx {

int CrosshairSync::connect(Listener listener)
{
    const int id = m_nextId++;
    m_listeners.push_back({id, std::move(listener)});
    return id;
}

void CrosshairSync::disconnect(int id)
{
    std::erase_if(m_listeners, [id](const Entry& e) { return e.id == id; });
}

int CrosshairSync::connectEntity(Scene& scene, Entity crosshair)
{
    return connect([&scene, crosshair](const Vec3& p) {
        scene.patchComponent<CrosshairViewComponent>(crosshair, [&](CrosshairViewComponent& c) { c.position = p; });
    });
}

void CrosshairSync::setBounds(const Vec3& min, const Vec3& max)
{
    m_min = min;
    m_max = max;
    m_hasBounds = true;
}

void CrosshairSync::setPosition(const Vec3& patient, int source)
{
    Vec3 p = patient;
    if (m_hasBounds) {
        p = {std::clamp(p.x, m_min.x, m_max.x), std::clamp(p.y, m_min.y, m_max.y), std::clamp(p.z, m_min.z, m_max.z)};
    }
    m_position = p;
    // Listeners may connect/disconnect while being notified: iterate over a copy of the ids.
    std::vector<int> ids;
    ids.reserve(m_listeners.size());
    for (const Entry& e : m_listeners)
        ids.push_back(e.id);
    for (const int id : ids) {
        if (id == source)
            continue;
        const auto it = std::find_if(m_listeners.begin(), m_listeners.end(), [id](const Entry& e) { return e.id == id; });
        if (it != m_listeners.end()) {
            const Listener fn = it->fn;
            fn(p);
        }
    }
}

} // namespace mvx
