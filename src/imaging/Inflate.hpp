// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Private to MVX::Imaging: a small, dependency-free DEFLATE (RFC 1951) / gzip (RFC 1952) decoder.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace mvx::detail {

/// Receives decompressed bytes in order, in chunks. Return false to abort decoding.
using InflateSink = std::function<bool(const std::uint8_t* data, std::size_t size)>;

/// Decodes a gzip stream (one member), streaming the output through `sink` so the caller never needs the
/// whole decompressed stream in memory. The CRC-32 and the size recorded in the trailer are verified.
/// Returns an empty string on success, otherwise a description of what is wrong.
[[nodiscard]] std::string gunzip(const std::uint8_t* data, std::size_t size, const InflateSink& sink);

} // namespace mvx::detail
