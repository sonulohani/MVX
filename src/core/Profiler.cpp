// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/core/Profiler.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>

namespace mvx {

namespace {
struct Store {
    std::mutex mutex;
    std::map<std::string, ZoneStats> zones;
};
Store& store()
{
    static Store s;
    return s;
}
} // namespace

std::atomic<int>& Profiler::flag() noexcept
{
    static std::atomic<int> f{-1};
    int v = f.load(std::memory_order_relaxed);
    if (v < 0) {
        const char* env = std::getenv("MVX_PROFILE");
        const int init = (env && *env && *env != '0') ? 1 : 0;
        f.compare_exchange_strong(v, init);   // loses against an earlier setEnabled(), which is intended
    }
    return f;
}

void Profiler::setEnabled(bool on) noexcept { flag().store(on ? 1 : 0, std::memory_order_relaxed); }

void Profiler::record(const char* name, std::chrono::nanoseconds elapsed)
{
    const double ms = std::chrono::duration<double, std::milli>(elapsed).count();
    Store& s = store();
    std::lock_guard lock(s.mutex);
    ZoneStats& z = s.zones[name];
    if (z.name.empty())
        z.name = name;
    ++z.count;
    z.totalMs += ms;
    z.maxMs = std::max(z.maxMs, ms);
}

std::vector<ZoneStats> Profiler::snapshot()
{
    Store& s = store();
    std::vector<ZoneStats> out;
    {
        std::lock_guard lock(s.mutex);
        out.reserve(s.zones.size());
        for (const auto& [n, z] : s.zones)
            out.push_back(z);
    }
    std::sort(out.begin(), out.end(), [](const ZoneStats& a, const ZoneStats& b) { return a.totalMs > b.totalMs; });
    return out;
}

void Profiler::reset()
{
    Store& s = store();
    std::lock_guard lock(s.mutex);
    s.zones.clear();
}

std::string Profiler::report()
{
    std::string out;
    char line[160];
    std::snprintf(line, sizeof line, "%-32s %8s %12s %12s %12s\n", "zone", "count", "total ms", "mean ms", "max ms");
    out += line;
    for (const ZoneStats& z : snapshot()) {
        std::snprintf(line, sizeof line, "%-32s %8llu %12.3f %12.3f %12.3f\n", z.name.c_str(),
                      static_cast<unsigned long long>(z.count), z.totalMs, z.meanMs(), z.maxMs);
        out += line;
    }
    return out;
}

} // namespace mvx
