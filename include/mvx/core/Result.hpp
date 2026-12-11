// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cassert>
#include <string>
#include <utility>
#include <variant>

#include <mvx/core/Export.hpp>

namespace mvx {

enum class ErrorCode {
    Ok = 0,
    InvalidArgument,
    InvalidEntity,
    InvalidHandle,
    InvalidConfiguration,
    HierarchyViolation,   ///< cycle, moving the root, ...
    NotEmpty,             ///< e.g. destroying an entity that still has children
    Unsupported,          ///< capability missing on this device/backend
    GraphicsInitFailed,
    ResourceCreationFailed,
    ShaderError,
    GraphCycle,           ///< render graph has a dependency cycle
    UnresolvedResource,   ///< render graph reads something nobody produces
    Duplicate,            ///< duplicate registration
    NotInitialized,
    Internal
};

[[nodiscard]] MVX_CORE_EXPORT const char* toString(ErrorCode code) noexcept;

struct Error {
    ErrorCode code = ErrorCode::Internal;
    std::string message;
};

/// Value-or-Error. Small C++20 stand-in for std::expected (C++23).
template<class T>
class [[nodiscard]] Result {
public:
    Result(T value) : m_data(std::in_place_index<0>, std::move(value)) {}
    Result(Error error) : m_data(std::in_place_index<1>, std::move(error)) {}

    [[nodiscard]] bool ok() const noexcept { return m_data.index() == 0; }
    explicit operator bool() const noexcept { return ok(); }

    [[nodiscard]] T& value() & { assert(ok()); return *std::get_if<0>(&m_data); }
    [[nodiscard]] const T& value() const& { assert(ok()); return *std::get_if<0>(&m_data); }
    [[nodiscard]] T&& value() && { assert(ok()); return std::move(*std::get_if<0>(&m_data)); }
    [[nodiscard]] const Error& error() const { assert(!ok()); return *std::get_if<1>(&m_data); }

    T& operator*() & { return value(); }
    const T& operator*() const& { return value(); }
    T* operator->() { return &value(); }
    const T* operator->() const { return &value(); }

private:
    std::variant<T, Error> m_data;
};

template<>
class [[nodiscard]] Result<void> {
public:
    Result() = default;
    Result(Error error) : m_error(std::move(error)), m_ok(false) {}

    [[nodiscard]] bool ok() const noexcept { return m_ok; }
    explicit operator bool() const noexcept { return m_ok; }
    [[nodiscard]] const Error& error() const { assert(!m_ok); return m_error; }

private:
    Error m_error;
    bool m_ok = true;
};

[[nodiscard]] inline Error makeError(ErrorCode code, std::string message)
{
    return Error{code, std::move(message)};
}

} // namespace mvx
