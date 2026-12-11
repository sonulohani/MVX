#pragma once

#include <cstdint>
#include <string_view>

namespace mvx {

/// Strongly typed renderer identity, derived from a stable name
/// (FNV-1a, constexpr). Duplicate ids are rejected when renderers register.
struct RendererId {
    std::uint32_t value = 0;

    [[nodiscard]] static constexpr RendererId fromName(std::string_view name) noexcept
    {
        std::uint32_t h = 2166136261u;
        for (char c : name) {
            h ^= static_cast<unsigned char>(c);
            h *= 16777619u;
        }
        return RendererId{h == 0 ? 1u : h};
    }
    [[nodiscard]] constexpr bool isValid() const noexcept { return value != 0; }
    friend constexpr bool operator==(RendererId, RendererId) = default;
};

} // namespace mvx
