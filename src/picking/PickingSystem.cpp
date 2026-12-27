// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/picking/PickingSystem.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <deque>
#include <mutex>
#include <unordered_map>

namespace mvx {

namespace {

using Clock = std::chrono::steady_clock;

struct Job {
    PickRequest request;
    PickCallback done;
    PickResult result;
    Clock::time_point queued;
    std::uint64_t recordedFrame = 0;
};

} // namespace

struct PickingSystem::State {
    mutable std::mutex mutex;
    std::deque<std::shared_ptr<Job>> pending;
    std::unordered_map<PickRequestId, std::shared_ptr<Job>> inFlight;
    std::vector<std::shared_ptr<Job>> finished; ///< cancelled or superseded, callback not yet run
    PickingStats stats;
    PickRequestId nextId = 1;
    bool closed = false;

    void count(PickStatus status)
    {
        switch (status) {
        case PickStatus::Completed: ++stats.completed; break;
        case PickStatus::Cancelled: ++stats.cancelled; break;
        case PickStatus::Superseded: ++stats.superseded; break;
        case PickStatus::Failed: ++stats.failed; break;
        }
    }

    /// Moves a job that will not be answered by the GPU to `finished`. Caller holds the mutex.
    void retire(std::shared_ptr<Job> job, PickStatus status)
    {
        job->result.status = status;
        job->result.hits.clear();
        finished.push_back(std::move(job));
    }

    /// Runs the callback of one answered job (mutex not held).
    void deliver(Job& job, std::uint64_t frame)
    {
        job.result.latencyMilliseconds = std::chrono::duration<double, std::milli>(Clock::now() - job.queued).count();
        job.result.latencyFrames = job.recordedFrame && frame > job.recordedFrame ? frame - job.recordedFrame : 0;
        {
            std::lock_guard lock(mutex);
            count(job.result.status);
            if (job.result.status == PickStatus::Completed) {
                stats.lastLatencyMilliseconds = job.result.latencyMilliseconds;
                stats.maxLatencyMilliseconds = std::max(stats.maxLatencyMilliseconds, job.result.latencyMilliseconds);
                if (job.result.gpuMilliseconds >= 0) {
                    stats.lastGpuMilliseconds = job.result.gpuMilliseconds;
                    stats.totalGpuMilliseconds += job.result.gpuMilliseconds;
                }
            }
        }
        if (auto done = std::move(job.done))
            done(job.result);
    }

    std::size_t deliverFinished(std::uint64_t frame)
    {
        std::vector<std::shared_ptr<Job>> jobs;
        {
            std::lock_guard lock(mutex);
            jobs.swap(finished);
        }
        for (auto& job : jobs)
            deliver(*job, frame);
        return jobs.size();
    }

    void failPending(const std::string& error)
    {
        std::lock_guard lock(mutex);
        for (auto& job : pending) {
            job->result.error = error;
            retire(std::move(job), PickStatus::Failed);
        }
        pending.clear();
    }
};

PickingSystem::PickingSystem(Engine& engine, PickingConfig config)
    : m_engine(engine), m_engineLifetime(engine.lifetime()), m_config(config), m_state(std::make_shared<State>())
{
    m_config.maxRequestsPerFrame = std::max(1u, m_config.maxRequestsPerFrame);
    m_config.maxInFlight = std::max(1u, m_config.maxInFlight);
}

PickingSystem::~PickingSystem()
{
    cancelAll();
    m_state->deliverFinished(0);
    std::lock_guard lock(m_state->mutex);
    m_state->closed = true; // GPU callbacks still on their way find nothing to do
}

Result<PickRequestId> PickingSystem::request(PickRequest request, PickCallback done)
{
    if (!request.snapshot || !done)
        return makeError(ErrorCode::InvalidArgument, "a pick request needs a snapshot and a callback");
    auto job = std::make_shared<Job>();
    job->request = std::move(request);
    job->done = std::move(done);
    job->queued = Clock::now();
    job->result.view = job->request.view;
    job->result.sceneId = job->request.snapshot->sceneId;
    job->result.sceneVersion = job->request.snapshot->sceneVersion;

    std::lock_guard lock(m_state->mutex);
    job->result.id = m_state->nextId;
    auto& pending = m_state->pending;
    auto same = pending.end();
    if (job->request.coalesceKey != 0)
        same = std::find_if(pending.begin(), pending.end(),
                            [&](const auto& j) { return j->request.coalesceKey == job->request.coalesceKey; });
    if (same == pending.end() && pending.size() >= m_config.maxPending)
        return makeError(ErrorCode::InvalidArgument, "too many queued picks");
    ++m_state->nextId;
    ++m_state->stats.submitted;
    const PickRequestId id = job->result.id;
    if (same != pending.end()) {
        m_state->retire(std::move(*same), PickStatus::Superseded);
        *same = std::move(job); // keeps the place in the queue, so hovering cannot starve
    } else {
        pending.push_back(std::move(job));
    }
    return id;
}

bool PickingSystem::cancel(PickRequestId id)
{
    std::lock_guard lock(m_state->mutex);
    auto& pending = m_state->pending;
    if (auto it = std::find_if(pending.begin(), pending.end(), [&](const auto& j) { return j->result.id == id; });
        it != pending.end()) {
        m_state->retire(std::move(*it), PickStatus::Cancelled);
        pending.erase(it);
        return true;
    }
    if (auto it = m_state->inFlight.find(id); it != m_state->inFlight.end()) {
        m_state->retire(std::move(it->second), PickStatus::Cancelled);
        m_state->inFlight.erase(it);
        return true;
    }
    return false;
}

std::size_t PickingSystem::cancelView(std::uint64_t view)
{
    std::lock_guard lock(m_state->mutex);
    std::size_t n = 0;
    auto& pending = m_state->pending;
    for (auto it = pending.begin(); it != pending.end();) {
        if ((*it)->result.view == view) {
            m_state->retire(std::move(*it), PickStatus::Cancelled);
            it = pending.erase(it);
            ++n;
        } else {
            ++it;
        }
    }
    for (auto it = m_state->inFlight.begin(); it != m_state->inFlight.end();) {
        if (it->second->result.view == view) {
            m_state->retire(std::move(it->second), PickStatus::Cancelled);
            it = m_state->inFlight.erase(it);
            ++n;
        } else {
            ++it;
        }
    }
    return n;
}

std::size_t PickingSystem::cancelAll()
{
    std::lock_guard lock(m_state->mutex);
    const std::size_t n = m_state->pending.size() + m_state->inFlight.size();
    for (auto& job : m_state->pending)
        m_state->retire(std::move(job), PickStatus::Cancelled);
    for (auto& [id, job] : m_state->inFlight)
        m_state->retire(std::move(job), PickStatus::Cancelled);
    m_state->pending.clear();
    m_state->inFlight.clear();
    return n;
}

std::size_t PickingSystem::record(rhi::CommandBuffer* cb)
{
    if (!cb)
        return 0;
    if (m_engineLifetime.expired()) {
        m_state->failPending("the engine was destroyed");
        m_state->deliverFinished(0);
        return 0;
    }
    rhi::Device* rhi = m_engine.graphics().rhi();
    m_state->deliverFinished(rhi->frameCount());

    std::size_t recorded = 0;
    while (recorded < m_config.maxRequestsPerFrame) {
        std::shared_ptr<Job> job;
        {
            std::lock_guard lock(m_state->mutex);
            if (m_state->pending.empty() || m_state->inFlight.size() >= m_config.maxInFlight)
                break;
            job = std::move(m_state->pending.front());
            m_state->pending.pop_front();
            m_state->inFlight.emplace(job->result.id, job);
        }
        ++recorded;
        job->recordedFrame = rhi->frameCount();

        rhi::ReadbackResult* timer = nullptr;
        if (m_config.gpuTiming && cb->beginTimer()) {
            auto result = std::make_shared<rhi::ReadbackResult>();
            timer = result.get();
            // Timers complete before the readbacks of their frame, so the time is there when the pick answers.
            result->completed = [result, job] {
                if (result->data.size() == sizeof(double)) {
                    double ns = 0;
                    std::memcpy(&ns, result->data.data(), sizeof(ns));
                    job->result.gpuMilliseconds = ns * 1e-6;
                }
            };
        }

        const PickRequest& r = job->request;
        auto status = m_engine.pickHitsHosted(
            r.snapshot, r.camera, r.options, cb,
            [state = m_state, job, rhi, engine = m_engineLifetime](PickAnswer answer) {
                {
                    std::lock_guard lock(state->mutex);
                    if (state->closed || state->inFlight.erase(job->result.id) == 0)
                        return; // cancelled meanwhile
                }
                job->result.status = answer.failed ? PickStatus::Failed : PickStatus::Completed;
                if (answer.failed)
                    job->result.error = answer.error.empty() ? "the pick readback did not complete" : answer.error;
                job->result.hits = std::move(answer.hits);
                if (engine.expired()) { // answered while the engine drains its device in its destructor
                    job->result.status = PickStatus::Failed;
                    job->result.error = "the engine was destroyed";
                    job->result.hits.clear();
                }
                state->deliver(*job, rhi->frameCount());
            });
        if (timer)
            cb->endTimer(timer);
        if (!status) {
            std::lock_guard lock(m_state->mutex);
            if (m_state->inFlight.erase(job->result.id) != 0) {
                job->result.error = status.error().message;
                m_state->retire(job, PickStatus::Failed);
            }
        }
        job->request.snapshot.reset(); // the pickers copied what their callbacks need
    }
    const std::uint64_t memory = m_engine.pickMemoryBytes() + rhi->resourceStats().readbackPoolBytes;
    std::lock_guard lock(m_state->mutex);
    m_state->stats.memoryBytes = memory;
    return recorded;
}

std::size_t PickingSystem::update()
{
    if (m_engineLifetime.expired()) {
        m_state->failPending("the engine was destroyed");
        return m_state->deliverFinished(0);
    }
    GraphicsContext& gfx = m_engine.graphics();
    rhi::Device* rhi = gfx.rhi();
    const auto answered = [this] {
        std::lock_guard lock(m_state->mutex);
        const PickingStats& s = m_state->stats;
        return s.completed + s.cancelled + s.superseded + s.failed;
    };
    const auto before = answered();
    rhi->pollReadbacks();
    m_state->deliverFinished(rhi->frameCount());

    bool work = false;
    {
        std::lock_guard lock(m_state->mutex);
        work = !m_state->pending.empty() && m_state->inFlight.size() < m_config.maxInFlight;
    }
    if (work && rhi->nextFrameReady()) {
        if (auto cb = gfx.beginOffscreenFrame(); cb) {
            record(cb.value());
            if (rhi->submitOffscreenFrame() != rhi::Device::FrameOpSuccess)
                m_state->failPending("submitting the pick frame failed");
        } else {
            m_state->failPending(cb.error().message);
        }
        m_state->deliverFinished(rhi->frameCount());
    }
    return static_cast<std::size_t>(answered() - before);
}

Result<void> PickingSystem::flush()
{
    while (busy()) {
        update();
        if (!m_engineLifetime.expired())
            m_engine.graphics().rhi()->finish();
    }
    if (!m_engineLifetime.expired())
        m_engine.graphics().rhi()->pollReadbacks();
    m_state->deliverFinished(0);
    return {};
}

bool PickingSystem::busy() const
{
    std::lock_guard lock(m_state->mutex);
    return !m_state->pending.empty() || !m_state->inFlight.empty() || !m_state->finished.empty();
}

PickingStats PickingSystem::stats() const
{
    std::lock_guard lock(m_state->mutex);
    PickingStats s = m_state->stats;
    s.pending = m_state->pending.size();
    s.inFlight = m_state->inFlight.size();
    return s;
}

} // namespace mvx
