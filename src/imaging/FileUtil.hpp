// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Private to MVX::Imaging: UTF-8 path and whole-file helpers shared by the format readers.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace mvx::detail {

inline std::filesystem::path pathFromUtf8(const std::string& s)
{
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

inline std::string pathToUtf8(const std::filesystem::path& p)
{
    const std::u8string s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}

/// Reads up to `maxBytes` from the start of the file. `wholeFile` tells whether that was all of it.
/// Returns false when the file cannot be opened or read.
inline bool readFilePrefix(const std::filesystem::path& path, std::size_t maxBytes, std::vector<std::uint8_t>& out,
                           bool& wholeFile)
{
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f)
        return false;
    const std::streamoff size = f.tellg();
    if (size < 0)
        return false;
    const std::size_t n = std::min(static_cast<std::size_t>(size), maxBytes);
    out.resize(n);
    f.seekg(0);
    if (n > 0 && !f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(n)))
        return false;
    wholeFile = static_cast<std::size_t>(size) <= maxBytes;
    return true;
}

inline bool readFileRange(const std::filesystem::path& path, std::uint64_t offset, std::size_t size,
                          std::uint8_t* out)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;
    f.seekg(static_cast<std::streamoff>(offset));
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(size)));
}

} // namespace mvx::detail
