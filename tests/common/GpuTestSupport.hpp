// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Helpers for GPU-dependent tests. Tests skip (not fail) when no Vulkan device
// is available, unless MVX_REQUIRE_GPU is set in the environment.

#include <QtTest>

#include <mvx/graphics/GraphicsContext.hpp>

namespace mvx::test {

inline Log testLog()
{
    return Log(std::make_shared<StderrLogger>(LogLevel::Warning), "test");
}

inline GraphicsConfig testGraphicsConfig()
{
    GraphicsConfig c;
    c.validationEnabled = qEnvironmentVariableIsEmpty("MVX_NO_VALIDATION");
    return c;
}

} // namespace mvx::test

/// Declares `std::unique_ptr<mvx::GraphicsContext> var` or skips the test.
#define MVX_CONTEXT_OR_SKIP(var)                                                                  \
    std::unique_ptr<mvx::GraphicsContext> var;                                                    \
    {                                                                                             \
        auto mvxCtxResult_ = mvx::GraphicsContext::createOwned(mvx::test::testGraphicsConfig(),   \
                                                               mvx::test::testLog());             \
        if (!mvxCtxResult_) {                                                                     \
            const QString mvxMsg_ = QString::fromStdString(mvxCtxResult_.error().message);        \
            if (qEnvironmentVariableIsSet("MVX_REQUIRE_GPU"))                                     \
                QFAIL(qPrintable("GPU required but unavailable: " + mvxMsg_));                    \
            QSKIP(qPrintable("no usable Vulkan device: " + mvxMsg_));                             \
        }                                                                                         \
        var = std::move(mvxCtxResult_).value();                                                   \
    }

/// Fails if the validation layer reported anything.
#define MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx) \
    QCOMPARE((qulonglong)(ctx)->validationMessageCount(), (qulonglong)0)
