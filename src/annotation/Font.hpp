// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mvx::annotation {

/// Built-in 5x7 dot-matrix font. A glyph is five columns, bit 0 of a column is the top row.
struct Glyph {
    std::uint8_t columns[5];
};

/// Glyph of a code point: ASCII 32..126, 0xB0 (degree) and 0xB2 (superscript two); anything else gives '?'.
[[nodiscard]] const Glyph& glyphFor(std::uint32_t codePoint);

/// Decodes UTF-8 into code points (invalid bytes become '?').
[[nodiscard]] std::vector<std::uint32_t> decodeUtf8(const std::string& text);

constexpr float kGlyphAdvance = 6.f;     ///< in glyph pixels: 5 columns + 1 spacing
constexpr float kLineAdvance = 9.f;      ///< 7 rows + 2 spacing
constexpr float kGlyphHeight = 7.f;

struct TextExtent {
    float width = 0, height = 0;         ///< glyph pixels
    std::size_t lines = 0;
};

[[nodiscard]] TextExtent textExtent(const std::vector<std::uint32_t>& cps);

/// Calls stroke(line, x0, x1, y) for every horizontal run of lit pixels: glyph-pixel coordinates of the run's
/// first and last pixel centre and the row centre, relative to the top-left of the text block. `line` is the
/// line's index, `lineWidth` its width in glyph pixels (for alignment).
void forEachStroke(const std::vector<std::uint32_t>& cps,
                   const std::function<void(std::size_t line, float lineWidth, float x0, float x1, float y)>& stroke);

} // namespace mvx::annotation
