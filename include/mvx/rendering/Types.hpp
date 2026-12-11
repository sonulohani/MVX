#pragma once

#include <cstdint>

namespace mvx {

/// Render queue category. Built-ins plus application-defined ones.
struct RenderCategory {
    std::uint32_t value = 0;

    static constexpr std::uint32_t kMaxCategories = 64;
    static constexpr RenderCategory custom(std::uint32_t n) { return RenderCategory{16 + n}; }
    friend constexpr bool operator==(RenderCategory, RenderCategory) = default;
};
namespace categories {
inline constexpr RenderCategory Opaque{0};
inline constexpr RenderCategory Transparent{1};
inline constexpr RenderCategory Volume{2};
inline constexpr RenderCategory Overlay{3};
inline constexpr RenderCategory Picking{4};
} // namespace categories

enum class LoadOp { Clear, Load };

/// Per-frame information handed to passes (conditional execution, animation).
struct FrameInfo {
    std::uint64_t frameIndex = 0;
    double timeSeconds = 0.0;
    std::uint32_t viewIndex = 0;
};

} // namespace mvx
