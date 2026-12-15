// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <typeindex>
#include <utility>

#include <mvx/core/Logger.hpp>
#include <mvx/graphics/Export.hpp>
#include <mvx/graphics/rhi/Rhi.hpp>

namespace mvx {

/// Everything that belongs to one Vulkan device rather than to one view: the rhi::Device wrapper, the
/// GPU memory accounting and the device-wide caches (GPU meshes, volume textures, ...).
///
/// Several GraphicsContext objects (one per view/engine) can sit on one SharedGpuResources; they all see the
/// same rhi::Device, the same `trackedBytes()` and the same caches, so a resource is uploaded once and counted
/// once however many views draw it. The object is reference counted: contexts and cache users hold it, and the
/// device (an owned one is destroyed, an adopted one detached) goes away with the last of them.
/// See docs/adr/0014-shared-gpu-resources.md.
///
/// Thread-safety: the cache registry and the byte counter are thread-safe. The rhi::Device is not: views that
/// share it must record their frames one after the other (the host serialises them).
class MVX_GRAPHICS_EXPORT SharedGpuResources {
public:
    ~SharedGpuResources();
    SharedGpuResources(const SharedGpuResources&) = delete;
    SharedGpuResources& operator=(const SharedGpuResources&) = delete;

    [[nodiscard]] rhi::Device* device() const noexcept { return m_device.get(); }
    [[nodiscard]] bool ownsDevice() const noexcept;

    /// Estimated bytes of GPU memory requested through MVX wrappers, summed over all views of the device.
    [[nodiscard]] std::uint64_t trackedBytes() const noexcept { return m_trackedBytes.load(); }
    void trackAllocation(std::int64_t deltaBytes) noexcept { m_trackedBytes.fetch_add(static_cast<std::uint64_t>(deltaBytes)); }

    /// Budget for tracked GPU memory (0 = unlimited, the default). Caches that can rebuild their contents (the
    /// mesh cache) evict least-recently-used entries that no frame is using to stay under it; allocations that
    /// cannot be evicted (volumes in use, render targets) may still exceed it, which is reported, not refused.
    /// Engines on one device set it from their ResourceConfig; the last value set wins.
    void setBudget(std::uint64_t bytes) noexcept { m_budget.store(bytes); }
    [[nodiscard]] std::uint64_t budget() const noexcept { return m_budget.load(); }
    /// Bytes by which tracked memory exceeds the budget (0 when within it or unlimited).
    [[nodiscard]] std::uint64_t overBudgetBytes() const noexcept
    {
        const std::uint64_t b = m_budget.load(), t = m_trackedBytes.load();
        return b != 0 && t > b ? t - b : 0;
    }

    /// The cache of type `T` registered under `key` (typically the address of the asset provider the cache
    /// serves), created with `make()` (returns std::shared_ptr<T>) on first use. Caches are reference counted
    /// by their users: the registry only keeps a weak reference, so a cache and the GPU memory in it are freed
    /// when the last engine/renderer using it lets go. `make` runs under the registry lock.
    template<class T, class Factory>
    [[nodiscard]] std::shared_ptr<T> acquire(const void* key, Factory&& make)
    {
        return std::static_pointer_cast<T>(acquireImpl(typeid(T), key, [&]() -> std::shared_ptr<void> { return make(); }));
    }
    /// Number of GraphicsContext objects (views) currently on this device.
    [[nodiscard]] int viewCount() const noexcept { return m_views.load(); }
    /// Number of live caches (diagnostics, tests).
    [[nodiscard]] std::size_t liveCacheCount() const;

    [[nodiscard]] std::uint64_t validationMessageCount() const noexcept { return m_validationCount.load(); }
    [[nodiscard]] bool validationActive() const noexcept { return m_validationActive; }

private:
    friend class GraphicsContext;
    SharedGpuResources() = default;
    [[nodiscard]] std::shared_ptr<void> acquireImpl(std::type_index type, const void* key,
                                                    const std::function<std::shared_ptr<void>()>& make);

    // Members are destroyed in reverse order: the caches registry (weak references only) first, the device last.
    std::unique_ptr<rhi::Device> m_device;
    std::atomic<std::uint64_t> m_trackedBytes{0};
    std::atomic<std::uint64_t> m_budget{0};
    std::atomic<std::uint64_t> m_validationCount{0};
    std::atomic<int> m_views{0};
    bool m_validationActive = false;
    mutable std::mutex m_mutex;
    std::map<std::pair<std::type_index, const void*>, std::weak_ptr<void>> m_caches;

    // adopted devices: registry key and the thread/slot count the sharing rules compare with
    void* m_adoptedKey = nullptr;
    std::thread::id m_thread;
    std::size_t m_slotCount = 0;
};

} // namespace mvx
