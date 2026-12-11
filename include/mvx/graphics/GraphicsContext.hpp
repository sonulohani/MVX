// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <rhi/qrhi.h>

#include <mvx/core/Logger.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/graphics/Export.hpp>
#include <mvx/graphics/GraphicsConfig.hpp>

class QVulkanInstance;

namespace mvx {

struct GraphicsCapabilities {
    std::string deviceName;
    bool discreteGpu = false;
    bool compute = false;
    bool threeDimensionalTextures = false;
    bool nonFillPolygonMode = false;   ///< wireframe
    bool timestamps = false;
    bool multiView = false;
    int maxTextureSize = 0;
    int maxColorAttachments = 0;
    int framesInFlight = 0;
    int uniformBufferAlignment = 0;
};

struct AdapterInfo {
    int index = 0;
    std::string name;
    bool discrete = false;
};

/// Who owns the underlying QRhi.
enum class ContextOwnership { Owned, Borrowed };

/// Thin MVX layer over a QRhi: ownership, capabilities, diagnostics.
///
/// Thread affinity: the thread that created the context (for borrowed contexts:
/// the thread the host QRhi lives on). Not thread-safe.
///
/// Owned contexts need a QGuiApplication (QVulkanInstance requirement).
class MVX_GRAPHICS_EXPORT GraphicsContext {
public:
    /// Model A: MVX creates the Vulkan instance and the QRhi.
    [[nodiscard]] static Result<std::unique_ptr<GraphicsContext>>
    createOwned(const GraphicsConfig& config, Log log = {});

    /// Model B: use a QRhi that someone else owns. It is never destroyed or
    /// frame-managed by MVX, and must outlive this object.
    [[nodiscard]] static Result<std::unique_ptr<GraphicsContext>>
    borrow(QRhi* rhi, Log log = {});

    /// Lists Vulkan adapters (needs a QGuiApplication).
    [[nodiscard]] static std::vector<AdapterInfo> enumerateAdapters();

    ~GraphicsContext();
    GraphicsContext(const GraphicsContext&) = delete;
    GraphicsContext& operator=(const GraphicsContext&) = delete;

    [[nodiscard]] QRhi* rhi() const noexcept { return m_rhi; }
    [[nodiscard]] ContextOwnership ownership() const noexcept { return m_ownership; }
    [[nodiscard]] bool ownsDevice() const noexcept { return m_ownership == ContextOwnership::Owned; }
    [[nodiscard]] const GraphicsCapabilities& capabilities() const noexcept { return m_caps; }
    [[nodiscard]] const Log& log() const noexcept { return m_log; }

    /// Projection fix-up for the active backend (Y flip, depth range).
    [[nodiscard]] QMatrix4x4 clipSpaceCorrection() const { return m_rhi->clipSpaceCorrMatrix(); }

    /// Number of Vulkan validation errors/warnings seen since creation
    /// (owned contexts with validation enabled only).
    [[nodiscard]] std::uint64_t validationMessageCount() const noexcept;
    [[nodiscard]] bool validationActive() const noexcept { return m_validationActive; }

    /// Estimated bytes of GPU memory requested through MVX wrappers.
    [[nodiscard]] std::uint64_t trackedGpuBytes() const noexcept { return m_trackedBytes.load(); }
    void trackAllocation(std::int64_t deltaBytes) noexcept { m_trackedBytes.fetch_add(static_cast<std::uint64_t>(deltaBytes)); }

    /// Engine-managed offscreen frame. Fails if the context is borrowed and a
    /// host frame may be active (the caller asserts it is not).
    [[nodiscard]] Result<QRhiCommandBuffer*> beginOffscreenFrame();
    [[nodiscard]] Result<void> endOffscreenFrame();

private:
    GraphicsContext() = default;

    QRhi* m_rhi = nullptr;
    std::unique_ptr<QVulkanInstance> m_instance;   // declared before use; destroyed AFTER m_rhi is deleted
    ContextOwnership m_ownership = ContextOwnership::Borrowed;
    GraphicsCapabilities m_caps;
    Log m_log;
    bool m_validationActive = false;
    std::uint64_t m_validationSinkId = 0;
    std::atomic<std::uint64_t> m_trackedBytes{0};
    std::atomic<std::uint64_t> m_validationCount{0};
    bool m_inFrame = false;

    void queryCapabilities();
};

} // namespace mvx
