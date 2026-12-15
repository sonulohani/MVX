// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/core/Logger.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/core/Version.hpp>

#include <cstdio>

namespace mvx {

Version runtimeVersion() noexcept { return {MVX_VERSION_MAJOR, MVX_VERSION_MINOR, MVX_VERSION_PATCH}; }

const char* toString(ErrorCode code) noexcept
{
    switch (code) {
    case ErrorCode::Ok: return "Ok";
    case ErrorCode::InvalidArgument: return "InvalidArgument";
    case ErrorCode::InvalidEntity: return "InvalidEntity";
    case ErrorCode::InvalidHandle: return "InvalidHandle";
    case ErrorCode::InvalidConfiguration: return "InvalidConfiguration";
    case ErrorCode::HierarchyViolation: return "HierarchyViolation";
    case ErrorCode::NotEmpty: return "NotEmpty";
    case ErrorCode::Unsupported: return "Unsupported";
    case ErrorCode::GraphicsInitFailed: return "GraphicsInitFailed";
    case ErrorCode::ResourceCreationFailed: return "ResourceCreationFailed";
    case ErrorCode::ShaderError: return "ShaderError";
    case ErrorCode::GraphCycle: return "GraphCycle";
    case ErrorCode::UnresolvedResource: return "UnresolvedResource";
    case ErrorCode::Duplicate: return "Duplicate";
    case ErrorCode::NotInitialized: return "NotInitialized";
    case ErrorCode::Internal: return "Internal";
    }
    return "Unknown";
}

void StderrLogger::log(LogLevel level, std::string_view category, std::string_view message)
{
    if (level < m_min)
        return;
    static constexpr const char* names[] = {"debug", "info", "warn", "error"};
    std::fprintf(stderr, "[mvx %s] %.*s: %.*s\n", names[static_cast<int>(level)],
                 static_cast<int>(category.size()), category.data(),
                 static_cast<int>(message.size()), message.data());
}

} // namespace mvx
