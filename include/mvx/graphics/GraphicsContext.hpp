// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <mvx/core/Logger.hpp>
#include <mvx/core/Math.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/graphics/Export.hpp>
#include <mvx/graphics/GraphicsConfig.hpp>
#include <mvx/graphics/SharedGpuResources.hpp>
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
/// A context is one *view* of a device: the device itself, the GPU memory accounting and the
/// device-wide resource caches live in a reference-counted SharedGpuResources that several contexts
/// can share (adopt() over a device that already has a context, createShared()).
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
    ///
    /// Adopting a VkDevice that another live adopted context (on the same thread, with at most as many
    /// `hostFramesInFlight`) already wraps does not create a second rhi::Device: the new context shares the
    /// first one's SharedGpuResources, so views of one host (one Engine per Qt Quick item, ...) share
    /// GPU meshes and volumes. Otherwise the context gets a device of its own.
    [[nodiscard]] static Result<std::unique_ptr<GraphicsContext>>
    adopt(const rhi::NativeDeviceHandles& handles, Log log = {});

    /// A further view of an existing device: same rhi::Device, caches and accounting, own frame state.
    /// Use it for several engines in one process that should share GPU resources
    /// (EngineBuilder::shareResourcesWith / useSharedResources).
    [[nodiscard]] static Result<std::unique_ptr<GraphicsContext>>
    createShared(std::shared_ptr<SharedGpuResources> resources, Log log = {});

    /// Lists Vulkan adapters.
    [[nodiscard]] static std::vector<AdapterInfo> enumerateAdapters(const GraphicsConfig& config = {});

    ~GraphicsContext();
    GraphicsContext(const GraphicsContext&) = delete;
    GraphicsContext& operator=(const GraphicsContext&) = delete;

    [[nodiscard]] rhi::Device* rhi() const noexcept { return m_device; }
    /// Device-wide state shared with every other context over this device.
    [[nodiscard]] const std::shared_ptr<SharedGpuResources>& sharedResources() const noexcept { return m_shared; }
    [[nodiscard]] ContextOwnership ownership() const noexcept { return m_ownership; }
    [[nodiscard]] bool ownsDevice() const noexcept { return m_ownership == ContextOwnership::Owned; }
    [[nodiscard]] const GraphicsCapabilities& capabilities() const noexcept { return m_caps; }
    [[nodiscard]] const Log& log() const noexcept { return m_log; }

    /// Projection fix-up for Vulkan clip space (Y flip, depth range).
    [[nodiscard]] Mat4f clipSpaceCorrection() const { return m_device->clipSpaceCorrMatrix(); }

    /// Number of Vulkan validation warnings/errors seen since creation
    /// (owned contexts with validation enabled only).
    [[nodiscard]] std::uint64_t validationMessageCount() const noexcept { return m_shared->validationMessageCount(); }
    [[nodiscard]] bool validationActive() const noexcept { return m_shared->validationActive(); }

    /// Estimated bytes of GPU memory requested through MVX wrappers, summed over all contexts that share
    /// the device (a resource shared by several views is counted once).
    [[nodiscard]] std::uint64_t trackedGpuBytes() const noexcept { return m_shared->trackedBytes(); }
    void trackAllocation(std::int64_t deltaBytes) noexcept { m_shared->trackAllocation(deltaBytes); }

    /// Engine-managed offscreen frame: MVX records, submits and waits (endOffscreenFrame completes
    /// readbacks). Not available on a context adopted without a queue.
    [[nodiscard]] Result<rhi::CommandBuffer*> beginOffscreenFrame();
    [[nodiscard]] Result<void> endOffscreenFrame();

    /// A frame the host is recording: `vkCommandBuffer` (a VkCommandBuffer, outside any render pass)
    /// belongs to the host and is never submitted by MVX. Call once per view per host frame; contexts that
    /// share a device and record into the same command buffer one after the other form one host frame.
    [[nodiscard]] Result<rhi::CommandBuffer*> beginHostedFrame(void* vkCommandBuffer);
    [[nodiscard]] Result<void> endHostedFrame();

    /// Frames that present to a window (needs a rhi::SwapChain; see mvx/graphics/rhi/Rhi.hpp).
    [[nodiscard]] Result<rhi::CommandBuffer*> beginSwapChainFrame(rhi::SwapChain& swapChain);
    /// Returns ErrorCode::Unsupported with message "swapchain out of date" when it must be recreated.
    [[nodiscard]] Result<void> endSwapChainFrame(rhi::SwapChain& swapChain);

private:
    GraphicsContext() = default;

    std::shared_ptr<SharedGpuResources> m_shared;   // first member: destroyed last
    rhi::Device* m_device = nullptr;
    ContextOwnership m_ownership = ContextOwnership::Borrowed;
    GraphicsCapabilities m_caps;
    Log m_log;

    void queryCapabilities();
    void attach() noexcept;   // counts this context as a view of m_shared
    bool m_attached = false;
};

} // namespace mvx
