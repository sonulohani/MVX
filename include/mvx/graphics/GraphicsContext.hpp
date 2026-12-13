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

#include <mvx/core/Logger.hpp>
#include <mvx/core/Math.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/graphics/Export.hpp>
#include <mvx/graphics/GraphicsConfig.hpp>
#include <mvx/graphics/rhi/Rhi.hpp>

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

/// Who owns the underlying Vulkan device.
enum class ContextOwnership { Owned, Borrowed };

/// Thin MVX layer over a Vulkan rhi::Device: ownership, capabilities, diagnostics, frames.
///
/// Thread affinity: the thread that created the context (for adopted contexts: the thread the
/// host renders on). Not thread-safe. No windowing system or Qt is needed to create one.
class MVX_GRAPHICS_EXPORT GraphicsContext {
public:
    /// Model A: MVX creates the Vulkan instance, device and queue. For rendering to a window set
    /// `config.instanceExtensions` (and optionally `queueFamilyCanPresent`) from your window system.
    [[nodiscard]] static Result<std::unique_ptr<GraphicsContext>>
    createOwned(const GraphicsConfig& config, Log log = {});

    /// Model B: use a Vulkan device someone else owns (Dear ImGui's backend, a game engine, Qt Quick ...).
    /// The handles are never destroyed by MVX and must outlive this object. Frames are recorded into
    /// the host's command buffers (beginHostedFrame); see docs/vulkan_interoperability.md.
    [[nodiscard]] static Result<std::unique_ptr<GraphicsContext>>
    adopt(const rhi::NativeDeviceHandles& handles, Log log = {});

    /// Lists Vulkan adapters.
    [[nodiscard]] static std::vector<AdapterInfo> enumerateAdapters(const GraphicsConfig& config = {});

    ~GraphicsContext();
    GraphicsContext(const GraphicsContext&) = delete;
    GraphicsContext& operator=(const GraphicsContext&) = delete;

    [[nodiscard]] rhi::Device* rhi() const noexcept { return m_device.get(); }
    [[nodiscard]] ContextOwnership ownership() const noexcept { return m_ownership; }
    [[nodiscard]] bool ownsDevice() const noexcept { return m_ownership == ContextOwnership::Owned; }
    [[nodiscard]] const GraphicsCapabilities& capabilities() const noexcept { return m_caps; }
    [[nodiscard]] const Log& log() const noexcept { return m_log; }

    /// Projection fix-up for Vulkan clip space (Y flip, depth range).
    [[nodiscard]] Mat4f clipSpaceCorrection() const { return m_device->clipSpaceCorrMatrix(); }

    /// Number of Vulkan validation warnings/errors seen since creation
    /// (owned contexts with validation enabled only).
    [[nodiscard]] std::uint64_t validationMessageCount() const noexcept { return m_validationCount.load(); }
    [[nodiscard]] bool validationActive() const noexcept { return m_validationActive; }

    /// Estimated bytes of GPU memory requested through MVX wrappers.
    [[nodiscard]] std::uint64_t trackedGpuBytes() const noexcept { return m_trackedBytes.load(); }
    void trackAllocation(std::int64_t deltaBytes) noexcept { m_trackedBytes.fetch_add(static_cast<std::uint64_t>(deltaBytes)); }

    /// Engine-managed offscreen frame: MVX records, submits and waits (endOffscreenFrame completes
    /// readbacks). Not available on a context adopted without a queue.
    [[nodiscard]] Result<rhi::CommandBuffer*> beginOffscreenFrame();
    [[nodiscard]] Result<void> endOffscreenFrame();

    /// A frame the host is recording: `vkCommandBuffer` (a VkCommandBuffer, outside any render pass)
    /// belongs to the host and is never submitted by MVX. Call once per host frame.
    [[nodiscard]] Result<rhi::CommandBuffer*> beginHostedFrame(void* vkCommandBuffer);
    [[nodiscard]] Result<void> endHostedFrame();

    /// Frames that present to a window (needs a rhi::SwapChain; see mvx/graphics/rhi/Rhi.hpp).
    [[nodiscard]] Result<rhi::CommandBuffer*> beginSwapChainFrame(rhi::SwapChain& swapChain);
    /// Returns ErrorCode::Unsupported with message "swapchain out of date" when it must be recreated.
    [[nodiscard]] Result<void> endSwapChainFrame(rhi::SwapChain& swapChain);

private:
    GraphicsContext() = default;

    std::unique_ptr<rhi::Device> m_device;
    ContextOwnership m_ownership = ContextOwnership::Borrowed;
    GraphicsCapabilities m_caps;
    Log m_log;
    bool m_validationActive = false;
    std::atomic<std::uint64_t> m_trackedBytes{0};
    std::atomic<std::uint64_t> m_validationCount{0};

    void queryCapabilities();
};

} // namespace mvx
