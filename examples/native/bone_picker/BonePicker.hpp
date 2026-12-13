// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <string>
#include <vector>

#include <mvx/core/Math.hpp>

/// Collects the points picked on the bone (the GPU does the picking: Engine::pickPoint) and measures them:
/// distance of the last two points, angle at the middle of the last three. World-space millimetres.
class BonePicker {
public:
    [[nodiscard]] const std::vector<mvx::Vec3>& points() const noexcept { return m_points; }
    /// One line per point plus the measurements; a hint when there are no points yet.
    [[nodiscard]] std::vector<std::string> summaryLines() const;

    void add(const mvx::Vec3& point) { m_points.push_back(point); }
    void undo()
    {
        if (!m_points.empty())
            m_points.pop_back();
    }
    void clear() { m_points.clear(); }

private:
    std::vector<mvx::Vec3> m_points;
};
