// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Lightweight CPU profiling zones. Disabled by default: a disabled zone costs one relaxed atomic
// load. Enable with Profiler::setEnabled(true) or the environment variable MVX_PROFILE=1 (read
// once, at first use). Thread-safe; zones may be recorded from any thread.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include <mvx/core/Export.hpp>

namespace mvx {

/// Aggregated timing of one named zone.
struct ZoneStats {
    std::string name;
    std::uint64_t count = 0;
    double totalMs = 0.0;
    double maxMs = 0.0;
    [[nodiscard]] double meanMs() const noexcept { return count ? totalMs / static_cast<double>(count) : 0.0; }
};

class MVX_CORE_EXPORT Profiler {
public:
    [[nodiscard]] static bool enabled() noexcept { return flag().load(std::memory_order_relaxed) > 0; }
    static void setEnabled(bool on) noexcept;

    /// Adds one sample to the zone `name` (a string with static lifetime is not required).
    static void record(const char* name, std::chrono::nanoseconds elapsed);

    /// Zones sorted by total time, largest first.
    [[nodiscard]] static std::vector<ZoneStats> snapshot();
    static void reset();
    /// A fixed-width table of `snapshot()`.
    [[nodiscard]] static std::string report();

private:
    static std::atomic<int>& flag() noexcept;   // -1: not read from the environment yet, 0: off, 1: on
};

/// Times its own scope into Profiler when profiling is enabled.
class ProfileZone {
public:
    explicit ProfileZone(const char* name) noexcept : m_name(name)
    {
        if (Profiler::enabled())
            m_start = std::chrono::steady_clock::now();
        else
            m_name = nullptr;
    }
    ~ProfileZone()
    {
        if (m_name)
            Profiler::record(m_name, std::chrono::steady_clock::now() - m_start);
    }
    ProfileZone(const ProfileZone&) = delete;
    ProfileZone& operator=(const ProfileZone&) = delete;

private:
    const char* m_name;
    std::chrono::steady_clock::time_point m_start;
};

} // namespace mvx

#define MVX_PROFILE_CONCAT2(a, b) a##b
#define MVX_PROFILE_CONCAT(a, b) MVX_PROFILE_CONCAT2(a, b)
/// `MVX_PROFILE_ZONE("mesh.upload");` times the rest of the enclosing scope.
#define MVX_PROFILE_ZONE(name) ::mvx::ProfileZone MVX_PROFILE_CONCAT(mvxZone_, __LINE__)(name)
