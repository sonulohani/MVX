#pragma once

#include <cstdint>

namespace mvx::literals {

constexpr std::uint64_t operator""_KiB(unsigned long long v) { return v * 1024ull; }
constexpr std::uint64_t operator""_MiB(unsigned long long v) { return v * 1024ull * 1024ull; }
constexpr std::uint64_t operator""_GiB(unsigned long long v) { return v * 1024ull * 1024ull * 1024ull; }

} // namespace mvx::literals
