// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include <mvx/core/Export.hpp>

namespace mvx {

enum class LogLevel { Debug, Info, Warning, Error };

/// Application-supplied sink. Implementations must be thread-safe: MVX may log
/// from the render-owning thread and from asset threads.
class MVX_CORE_EXPORT ILogger {
public:
    virtual ~ILogger() = default;
    virtual void log(LogLevel level, std::string_view category, std::string_view message) = 0;
};

using LoggerPtr = std::shared_ptr<ILogger>;

/// Logger forwarding to a callable.
class CallbackLogger final : public ILogger {
public:
    using Callback = std::function<void(LogLevel, std::string_view, std::string_view)>;
    explicit CallbackLogger(Callback cb) : m_cb(std::move(cb)) {}
    void log(LogLevel level, std::string_view category, std::string_view message) override
    {
        if (m_cb)
            m_cb(level, category, message);
    }

private:
    Callback m_cb;
};

/// Logger writing to stderr (useful default for tools and tests).
class MVX_CORE_EXPORT StderrLogger final : public ILogger {
public:
    explicit StderrLogger(LogLevel minimum = LogLevel::Info) : m_min(minimum) {}
    void log(LogLevel level, std::string_view category, std::string_view message) override;

private:
    LogLevel m_min;
};

/// Null-tolerant logging front end: all engine code logs through this.
class Log {
public:
    Log() = default;
    explicit Log(LoggerPtr logger, std::string category = "mvx")
        : m_logger(std::move(logger)), m_category(std::move(category)) {}

    [[nodiscard]] Log withCategory(std::string category) const { return Log(m_logger, std::move(category)); }

    void debug(std::string_view m) const { write(LogLevel::Debug, m); }
    void info(std::string_view m) const { write(LogLevel::Info, m); }
    void warning(std::string_view m) const { write(LogLevel::Warning, m); }
    void error(std::string_view m) const { write(LogLevel::Error, m); }

    [[nodiscard]] const LoggerPtr& logger() const noexcept { return m_logger; }

private:
    void write(LogLevel l, std::string_view m) const
    {
        if (m_logger)
            m_logger->log(l, m_category, m);
    }
    LoggerPtr m_logger;
    std::string m_category = "mvx";
};

} // namespace mvx
