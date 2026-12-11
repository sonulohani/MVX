// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Implementation detail of mvx::Scene. Includes EnTT; nothing here is part of
// the supported public API. See docs/entity_component_model.md.

#include <cstdint>
#include <unordered_set>
#include <vector>

#include <entt/entity/registry.hpp>

#include <mvx/scene/Entity.hpp>
#include <mvx/scene/SceneChangeSet.hpp>

namespace mvx::detail {

struct SceneData {
    entt::registry registry;
    std::uint32_t sceneId = 0;
    entt::entity root = entt::null;
    std::uint64_t version = 0;
    std::uint64_t lastCommitVersion = 0;

    SceneChangeSet pending;
    std::unordered_set<std::uint32_t> pendingCreated;
    std::unordered_set<std::uint32_t> pendingChanged;
    std::vector<entt::entity> dirtyRoots;   ///< where world-dirty marking started

    [[nodiscard]] Entity toEntity(entt::entity e) const noexcept
    {
        return Entity{static_cast<std::uint32_t>(e), sceneId};
    }
    [[nodiscard]] static entt::entity toRaw(Entity e) noexcept { return static_cast<entt::entity>(e.id); }
    [[nodiscard]] bool isValid(Entity e) const noexcept
    {
        return !e.isNull() && e.scene == sceneId && registry.valid(toRaw(e));
    }

    void markChanged(Entity e)
    {
        ++version;
        if (pendingCreated.contains(e.id) || pendingChanged.contains(e.id))
            return;
        pendingChanged.insert(e.id);
        pending.changed.push_back(e);
    }
};

} // namespace mvx::detail
