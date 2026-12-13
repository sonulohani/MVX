// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <algorithm>

namespace mvx {

/// Integer 2D size. Same accessor names as QSize so graphics code reads alike.
class Size {
public:
    constexpr Size() noexcept = default;
    constexpr Size(int w, int h) noexcept : m_w(w), m_h(h) {}
    [[nodiscard]] constexpr int width() const noexcept { return m_w; }
    [[nodiscard]] constexpr int height() const noexcept { return m_h; }
    constexpr void setWidth(int w) noexcept { m_w = w; }
    constexpr void setHeight(int h) noexcept { m_h = h; }
    /// True when either dimension is <= 0.
    [[nodiscard]] constexpr bool isEmpty() const noexcept { return m_w <= 0 || m_h <= 0; }
    /// True when both dimensions are >= 0.
    [[nodiscard]] constexpr bool isValid() const noexcept { return m_w >= 0 && m_h >= 0; }
    friend constexpr bool operator==(const Size&, const Size&) noexcept = default;

private:
    int m_w = -1;
    int m_h = -1;
};

/// Integer 2D point (top-left origin in all MVX pixel APIs).
class Point {
public:
    constexpr Point() noexcept = default;
    constexpr Point(int x, int y) noexcept : m_x(x), m_y(y) {}
    [[nodiscard]] constexpr int x() const noexcept { return m_x; }
    [[nodiscard]] constexpr int y() const noexcept { return m_y; }
    constexpr void setX(int x) noexcept { m_x = x; }
    constexpr void setY(int y) noexcept { m_y = y; }
    friend constexpr bool operator==(const Point&, const Point&) noexcept = default;

private:
    int m_x = 0;
    int m_y = 0;
};

} // namespace mvx
