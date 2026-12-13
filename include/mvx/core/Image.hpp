// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <mvx/core/Export.hpp>
#include <mvx/core/Geometry2D.hpp>
#include <mvx/core/Result.hpp>

namespace mvx {

/// A CPU-side 8-bit image (the result of a GPU readback). Replaces QImage in the
/// Qt-free API.
struct MVX_CORE_EXPORT Image {
    enum class Format { Invalid, RGBA8, BGRA8 };

    Format format = Format::Invalid;
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> data;   ///< tightly packed rows, top row first

    [[nodiscard]] bool isNull() const noexcept { return format == Format::Invalid || width <= 0 || height <= 0; }
    [[nodiscard]] Size size() const noexcept { return {width, height}; }
    [[nodiscard]] std::size_t bytesPerLine() const noexcept { return static_cast<std::size_t>(width) * 4; }
    [[nodiscard]] const std::uint8_t* scanLine(int y) const noexcept { return data.data() + bytesPerLine() * static_cast<std::size_t>(y); }
    [[nodiscard]] std::uint8_t* scanLine(int y) noexcept { return data.data() + bytesPerLine() * static_cast<std::size_t>(y); }

    /// Pixel as 0xAARRGGBB regardless of the storage order (like QImage::pixel).
    [[nodiscard]] std::uint32_t pixel(int x, int y) const noexcept;

    /// Returns a copy converted to RGBA8 byte order.
    [[nodiscard]] Image toRgba8() const;

    /// Writes an (uncompressed) PNG. Returns false when the file cannot be written.
    [[nodiscard]] bool savePng(const std::string& path) const;
};

} // namespace mvx
