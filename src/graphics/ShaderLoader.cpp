// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/graphics/ShaderLoader.hpp>

#include <cstdio>
#include <map>
#include <mutex>

namespace mvx {

namespace {

struct Embedded {
    const std::uint32_t* words;
    std::size_t count;
};

std::mutex& registryMutex()
{
    static std::mutex m;
    return m;
}

std::map<std::string, Embedded, std::less<>>& registry()
{
    static std::map<std::string, Embedded, std::less<>> r;
    return r;
}

} // namespace

void registerEmbeddedShader(const char* name, const std::uint32_t* words, std::size_t wordCount)
{
    std::lock_guard lock(registryMutex());
    registry()[name] = {words, wordCount};
}

Result<rhi::Shader> loadShader(std::string_view nameOrPath)
{
    const bool isPath = nameOrPath.find('/') != std::string_view::npos || nameOrPath.find('\\') != std::string_view::npos ||
                        (nameOrPath.size() > 4 && nameOrPath.substr(nameOrPath.size() - 4) == ".spv");
    if (!isPath) {
        std::lock_guard lock(registryMutex());
        if (auto it = registry().find(nameOrPath); it != registry().end())
            return rhi::Shader(it->second.words, it->second.count);
        return makeError(ErrorCode::ShaderError, "no embedded shader named '" + std::string(nameOrPath) + "'");
    }

    const std::string path(nameOrPath);
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return makeError(ErrorCode::ShaderError, "cannot open shader '" + path + "'");
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size <= 0 || size % 4 != 0) {
        std::fclose(f);
        return makeError(ErrorCode::ShaderError, "'" + path + "' is not a SPIR-V binary");
    }
    std::vector<std::uint32_t> words(static_cast<std::size_t>(size) / 4);
    const bool ok = std::fread(words.data(), 1, static_cast<std::size_t>(size), f) == static_cast<std::size_t>(size);
    std::fclose(f);
    if (!ok || words.empty() || words[0] != 0x07230203u)
        return makeError(ErrorCode::ShaderError, "'" + path + "' is not a SPIR-V binary");
    return rhi::Shader(std::move(words));
}

} // namespace mvx
