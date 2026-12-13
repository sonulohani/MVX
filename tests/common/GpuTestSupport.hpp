// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Helpers for GPU-dependent tests. Tests skip (not fail) when no Vulkan device
// is available, unless MVX_REQUIRE_GPU is set in the environment.

#include <QtTest>

#include <mvx/core/Image.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/graphics/rhi/Native.hpp>

#include <algorithm>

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

/// An 8-bit RGBA pixel with the accessors tests need (Qt-free stand-in for QColor).
struct Color {
    int r = 0, g = 0, b = 0, a = 255;
    constexpr Color() = default;
    constexpr Color(int red, int green, int blue, int alpha = 255) : r(red), g(green), b(blue), a(alpha) {}
    [[nodiscard]] int red() const { return r; }
    [[nodiscard]] int green() const { return g; }
    [[nodiscard]] int blue() const { return b; }
    [[nodiscard]] int alpha() const { return a; }
    [[nodiscard]] double redF() const { return r / 255.0; }
    [[nodiscard]] double greenF() const { return g / 255.0; }
    [[nodiscard]] double blueF() const { return b / 255.0; }
    [[nodiscard]] QString name() const { return QStringLiteral("#%1%2%3").arg(r, 2, 16, QLatin1Char('0')).arg(g, 2, 16, QLatin1Char('0')).arg(b, 2, 16, QLatin1Char('0')); }
    friend bool operator==(const Color&, const Color&) = default;
};

inline Color pixelColor(const Image& img, int x, int y)
{
    const std::uint32_t p = img.pixel(x, y);
    return Color(int((p >> 16) & 0xff), int((p >> 8) & 0xff), int(p & 0xff), int(p >> 24));
}

inline bool sameImage(const Image& a, const Image& b)
{
    return a.format == b.format && a.width == b.width && a.height == b.height && a.data == b.data;
}

/// True when the device supports `samples`x MSAA.
inline bool supportsSamples(rhi::Device* dev, int samples)
{
    const auto counts = dev->supportedSampleCounts();
    return std::find(counts.begin(), counts.end(), samples) != counts.end();
}

/// Handles of the Vulkan device behind `owner`, as a host application would pass them to
/// GraphicsContext::adopt() / EngineBuilder::useExternalContext().
inline rhi::NativeDeviceHandles nativeHandles(GraphicsContext& owner, bool withQueue = true)
{
    const rhi::NativeDeviceInfo n = rhi::nativeDevice(*owner.rhi());
    rhi::NativeDeviceHandles h;
    h.instance = n.instance;
    h.physicalDevice = n.physicalDevice;
    h.device = n.device;
    h.queueFamilyIndex = n.queueFamilyIndex;
    h.queue = withQueue ? n.queue : nullptr;
    h.hostFramesInFlight = 3;
    return h;
}

} // namespace mvx::test

namespace QTest {
template<>
inline char* toString(const mvx::test::Color& c)
{
    return toString(QStringLiteral("rgba(%1,%2,%3,%4)").arg(c.r).arg(c.g).arg(c.b).arg(c.a));
}
} // namespace QTest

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
