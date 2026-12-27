// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Asynchronous picking (docs/picking_system.md): requests are queued from any thread, recorded into frames on the
// render thread and answered through callbacks once the GPU has finished, without ever waiting for it.
//
//   mvx::PickingSystem picking(*engine);
//   mvx::PickRequest r;
//   r.snapshot = engine->extract(scene);
//   r.camera = camera;
//   r.options.viewport = size;
//   r.options.pixel = cursor;
//   picking.request(r, [](const mvx::PickResult& result) { ... });
//   // every iteration of the application's loop:
//   picking.update();

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <mvx/core/Result.hpp>
#include <mvx/engine/Engine.hpp>
#include <mvx/picking/Export.hpp>

namespace mvx {

using PickRequestId = std::uint64_t;

/// PickOptions with every target enabled (the default of a PickRequest).
[[nodiscard]] inline PickOptions pickEverything()
{
    PickOptions o;
    o.query.targets = PickTargets::All;
    return o;
}

struct PickRequest {
    std::shared_ptr<const SceneRenderData> snapshot; ///< what to pick in (Engine::extract)
    Entity camera;
    PickOptions options = pickEverything();          ///< viewport, pixel, layers, clip planes and the query
    std::uint64_t view = 0;          ///< application's id of the view, for cancelView()
    std::uint64_t coalesceKey = 0;   ///< nonzero: replaces a not yet recorded request with the same key (hovering)
};

enum class PickStatus : std::uint8_t {
    Completed,  ///< `hits` is the answer (possibly empty: nothing there)
    Cancelled,  ///< cancel(), cancelView() or destruction of the PickingSystem
    Superseded, ///< replaced by a newer request with the same coalesceKey before it was recorded
    Failed      ///< it could not be recorded or read back (`error`)
};

struct PickResult {
    PickRequestId id = 0;
    PickStatus status = PickStatus::Completed;
    std::uint64_t view = 0;
    std::uint32_t sceneId = 0;       ///< of the snapshot that was picked
    std::uint64_t sceneVersion = 0;
    std::vector<PickHit> hits;       ///< ordered by pickHitBefore()
    std::string error;
    double latencyMilliseconds = 0.0; ///< from request() to the callback
    std::uint64_t latencyFrames = 0;  ///< GPU frames from recording to the callback
    double gpuMilliseconds = -1.0;    ///< GPU time of this pick; negative when unknown

    [[nodiscard]] const PickHit* nearest() const noexcept { return hits.empty() ? nullptr : &hits.front(); }
    /// True when the scene changed since the picked snapshot was extracted. Call on the scene's thread.
    [[nodiscard]] bool isStale(const Scene& scene) const noexcept
    {
        return scene.id() != sceneId || scene.version() != sceneVersion;
    }
    /// Drops hits whose entity no longer exists in `scene` (scene thread). Returns how many were dropped.
    std::size_t removeDestroyed(const Scene& scene)
    {
        return std::erase_if(hits, [&](const PickHit& h) { return !scene.isValid(h.entity); });
    }
};

/// Runs on the render thread (from update(), record() or the frame begin that retires the readback), except that
/// destroying the PickingSystem cancels on the destroying thread. A callback may make new requests.
using PickCallback = std::function<void(const PickResult&)>;

struct PickingConfig {
    std::uint32_t maxRequestsPerFrame = 16; ///< recorded into one frame at most; the rest wait
    std::uint32_t maxInFlight = 64;         ///< recorded and not yet answered
    std::uint32_t maxPending = 1024;        ///< queued; request() fails beyond this
    bool gpuTiming = true;                  ///< measure PickResult::gpuMilliseconds where the device can
};

/// Profiling counters.
struct PickingStats {
    std::uint64_t submitted = 0;
    std::uint64_t completed = 0;
    std::uint64_t cancelled = 0;
    std::uint64_t superseded = 0;
    std::uint64_t failed = 0;
    std::size_t pending = 0;                ///< queued, not yet recorded
    std::size_t inFlight = 0;               ///< recorded, waiting for the GPU
    double lastGpuMilliseconds = -1.0;
    double totalGpuMilliseconds = 0.0;
    double lastLatencyMilliseconds = 0.0;
    double maxLatencyMilliseconds = 0.0;
    std::uint64_t memoryBytes = 0;          ///< pick targets, uniform buffers and pooled readback buffers
};

/// request(), cancel*() and stats() may be called from any thread; everything else belongs to the engine's render
/// thread. Destroy it before the Engine; if the engine goes first, pending requests fail.
class MVX_PICKING_EXPORT PickingSystem {
public:
    explicit PickingSystem(Engine& engine, PickingConfig config = {});
    ~PickingSystem();
    PickingSystem(const PickingSystem&) = delete;
    PickingSystem& operator=(const PickingSystem&) = delete;

    /// Queues a pick. Fails (without calling `done`) for a null snapshot or callback or when the queue is full.
    [[nodiscard]] Result<PickRequestId> request(PickRequest request, PickCallback done);
    /// The request's callback gets PickStatus::Cancelled (at the next update()/record()); false when unknown or
    /// already answered.
    bool cancel(PickRequestId id);
    std::size_t cancelView(std::uint64_t view);
    std::size_t cancelAll();

    /// Records queued picks into a frame the caller has open (a host's frame or a swap chain frame), outside any
    /// render pass. Returns how many were recorded. Answers arrive once the frame has completed.
    std::size_t record(rhi::CommandBuffer* commandBuffer);
    /// Standalone use, between frames: answers finished picks, then records queued ones into a frame of its own
    /// that is submitted without waiting. Never blocks: when the GPU is behind, picks stay queued. Returns the
    /// number of callbacks run.
    std::size_t update();
    /// Records and waits until every request has been answered (tests, shutdown, tools).
    [[nodiscard]] Result<void> flush();

    /// Queued or in flight requests exist (keep calling update()).
    [[nodiscard]] bool busy() const;
    [[nodiscard]] PickingStats stats() const;
    [[nodiscard]] const PickingConfig& config() const noexcept { return m_config; }

private:
    struct State;
    Engine& m_engine;
    std::weak_ptr<const void> m_engineLifetime;
    PickingConfig m_config;
    std::shared_ptr<State> m_state; ///< shared with the in-flight GPU callbacks
};

} // namespace mvx
