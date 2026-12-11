// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace mvx {

/// Lightweight handle to an entity inside one Scene.
///
///  * `id` carries the EnTT index + version, so a handle becomes invalid when
///    its entity is destroyed even if the slot is recycled (stale detection).
///  * `scene` identifies the owning Scene (ownership validation).
///
/// Entities are trivially copyable, comparable and hashable. The null entity
/// is `Entity{}`.
struct Entity {
    static constexpr std::uint32_t kNullId = 0xFFFFFFFFu;

    std::uint32_t id = kNullId;
    std::uint32_t scene = 0;

    [[nodiscard]] constexpr bool isNull() const noexcept { return id == kNullId; }
    explicit constexpr operator bool() const noexcept { return !isNull(); }
    friend constexpr bool operator==(const Entity&, const Entity&) = default;
};

} // namespace mvx

template<>
struct std::hash<mvx::Entity> {
    std::size_t operator()(const mvx::Entity& e) const noexcept
    {
        return (static_cast<std::size_t>(e.scene) << 32) ^ e.id;
    }
};
