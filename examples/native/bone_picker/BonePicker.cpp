// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "BonePicker.hpp"

#include <cstdio>

#include <mvx/medical/Measurements.hpp>

using namespace mvx;

namespace {
template <class... Args>
std::string format(const char* fmt, Args... args)
{
    char buf[160];
    std::snprintf(buf, sizeof buf, fmt, args...);
    return buf;
}
} // namespace

std::vector<std::string> BonePicker::summaryLines() const
{
    if (m_points.empty())
        return {"Click the bone to place points"};
    std::vector<std::string> lines;
    for (std::size_t i = 0; i < m_points.size(); ++i) {
        const Vec3& p = m_points[i];
        lines.push_back(format("P%zu  (%.1f, %.1f, %.1f) mm", i + 1, p.x, p.y, p.z));
    }
    const std::size_t n = m_points.size();
    if (n >= 2)
        lines.push_back(format("|P%zu P%zu| = %.2f mm", n - 1, n, distanceMm(m_points[n - 2], m_points[n - 1])));
    if (n >= 3)
        lines.push_back(format("angle at P%zu = %.1f deg", n - 1, angleDegrees(m_points[n - 3], m_points[n - 2], m_points[n - 1])));
    return lines;
}
