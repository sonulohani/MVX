// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <vector>

#include <mvx/scene/Entity.hpp>

namespace mvx {

/// Entity-level record of what happened between two Scene::commit() calls.
/// A changed entity's descendants have implicitly new world transforms when
/// its transform changed. Destroyed entities are stale handles (identity only).
struct SceneChangeSet {
    std::uint64_t fromVersion = 0;
    std::uint64_t toVersion = 0;
    std::vector<Entity> created;
    std::vector<Entity> changed;     ///< excludes entities listed in `created`
    std::vector<Entity> destroyed;   ///< excludes entities created and destroyed within the window

    [[nodiscard]] bool empty() const noexcept { return created.empty() && changed.empty() && destroyed.empty(); }
};

} // namespace mvx
