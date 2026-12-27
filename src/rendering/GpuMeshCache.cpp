// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/GpuMeshCache.hpp>
#include <mvx/core/Profiler.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <vector>

namespace mvx {

GpuMeshCache::GpuMeshCache(GraphicsContext& graphics, std::shared_ptr<IMeshProvider> provider, Log log)
    : m_shared(graphics.sharedResources()), m_device(graphics.rhi()), m_provider(std::move(provider)),
      m_log(log.withCategory("mesh-cache"))
{
}

std::size_t GpuMeshCache::residentCount() const noexcept
{
    std::lock_guard lock(m_mutex);
    return m_meshes.size();
}
std::uint64_t GpuMeshCache::residentBytes() const noexcept
{
    std::lock_guard lock(m_mutex);
    return m_bytes;
}
std::uint64_t GpuMeshCache::uploadCount() const noexcept
{
    std::lock_guard lock(m_mutex);
    return m_uploads;
}
std::uint64_t GpuMeshCache::deferredCount() const noexcept
{
    std::lock_guard lock(m_mutex);
    return m_deferred;
}

std::uint64_t GpuMeshCache::budgetEvictionCount() const noexcept
{
    std::lock_guard lock(m_mutex);
    return m_budgetEvictions;
}
std::uint64_t GpuMeshCache::overBudgetUploadCount() const noexcept
{
    std::lock_guard lock(m_mutex);
    return m_overBudgetUploads;
}

void GpuMeshCache::setUploadPolicy(bool asyncPreparation, std::uint64_t bytesPerFrame) noexcept
{
    std::lock_guard lock(m_mutex);
    m_async = asyncPreparation;
    m_bytesPerFrame = bytesPerFrame;
}
std::size_t GpuMeshCache::pendingCount() const noexcept
{
    std::lock_guard lock(m_mutex);
    return m_pending.size();
}
std::uint64_t GpuMeshCache::throttledCount() const noexcept
{
    std::lock_guard lock(m_mutex);
    return m_throttled;
}

GpuMeshCache::~GpuMeshCache()
{
    {   // workers hold only the CPU mesh, but finish them before the cache goes away
        std::lock_guard lock(m_mutex);
        for (auto& [h, p] : m_pending)
            if (p.data.valid())
                p.data.wait();
        m_pending.clear();
    }
    releaseAll();
}

std::shared_ptr<GpuMeshCache::Prepared> GpuMeshCache::prepare(std::shared_ptr<const TriangleMesh> cpu)
{
    MVX_PROFILE_ZONE("mesh.prepare");
    auto out = std::make_shared<Prepared>();
    // Interleave position + normal (compute normals when the mesh has none).
    std::vector<Vec3f> normals;
    const std::vector<Vec3f>* nrm = &cpu->normals;
    if (cpu->normals.empty()) {
        TriangleMesh tmp = *cpu;
        tmp.computeNormals();
        normals = std::move(tmp.normals);
        nrm = &normals;
    }
    out->vertices.resize(cpu->positions.size() * 6);
    for (std::size_t i = 0; i < cpu->positions.size(); ++i) {
        std::memcpy(&out->vertices[i * 6], &cpu->positions[i], sizeof(Vec3f));
        std::memcpy(&out->vertices[i * 6 + 3], &(*nrm)[i], sizeof(Vec3f));
    }
    out->cpu = std::move(cpu);
    return out;
}

bool GpuMeshCache::makeRoom(std::uint64_t incoming)
{
    const std::uint64_t budget = m_shared->budget();
    if (budget == 0)
        return true;
    while (m_shared->trackedBytes() + incoming > budget) {
        auto victim = m_meshes.end();
        for (auto it = m_meshes.begin(); it != m_meshes.end(); ++it) {
            if (it->second.lastUsedFrame >= m_frame)   // handed out in this frame: its pointer may be in use
                continue;
            if (victim == m_meshes.end() || it->second.lastUsedFrame < victim->second.lastUsedFrame)
                victim = it;
        }
        if (victim == m_meshes.end())
            return false;
        release(victim->second);
        m_meshes.erase(victim);
        ++m_budgetEvictions;
    }
    return true;
}

void GpuMeshCache::release(GpuMesh& mesh)
{
    m_bytes -= static_cast<std::uint64_t>(mesh.bytes);
    m_shared->trackAllocation(-mesh.bytes);
    mesh.vertexBuffer.reset(); // deleteLater: safe with in-flight frames
    mesh.indexBuffer.reset();
}

void GpuMeshCache::releaseAll()
{
    std::lock_guard lock(m_mutex);
    for (auto& [h, m] : m_meshes)
        release(m);
    m_meshes.clear();
    m_pending.clear();
}

void GpuMeshCache::beginFrame(std::uint64_t frameIndex)
{
    std::lock_guard lock(m_mutex);
    if (frameIndex > m_frame)
        m_uploadedThisFrame = 0;   // a new frame: the upload allowance starts over
    m_frame = std::max(m_frame, frameIndex);
    for (auto it = m_meshes.begin(); it != m_meshes.end();) {
        if (m_frame > it->second.lastUsedFrame + m_evictionAge) {
            release(it->second);
            it = m_meshes.erase(it);
        } else {
            ++it;
        }
    }
}

const GpuMesh* GpuMeshCache::acquire(MeshHandle handle, rhi::ResourceUpdateBatch* updates)
{
    if (!m_provider || !handle.isValid())
        return nullptr;
    std::lock_guard lock(m_mutex);
    const std::uint64_t revision = m_provider->revision(handle);
    auto it = m_meshes.find(handle);
    if (revision == 0) { // unknown or removed
        m_pending.erase(handle);
        if (it != m_meshes.end()) {
            release(it->second);
            m_meshes.erase(it);
        }
        return nullptr;
    }
    if (it != m_meshes.end() && it->second.revision == revision) {
        it->second.lastUsedFrame = m_frame;
        if (!m_device->isAvailable(it->second.uploadStamp)) { // uploaded in a frame that is not ordered before this one
            ++m_deferred;
            return nullptr;
        }
        return &it->second;
    }

    MVX_PROFILE_ZONE("mesh.gpuUpload");
    const auto cpuMesh = m_provider->mesh(handle);
    if (!cpuMesh || cpuMesh->positions.empty() || cpuMesh->indices.empty()) {
        m_pending.erase(handle);
        return nullptr;
    }

    std::shared_ptr<Prepared> prepared;
    if (m_async) {
        auto pit = m_pending.find(handle);
        if (pit == m_pending.end() || pit->second.revision != revision) {   // (re)start preparation
            Pending p;
            p.revision = revision;
            p.data = std::async(std::launch::async, [cpuMesh] { return prepare(cpuMesh); }).share();
            pit = m_pending.insert_or_assign(handle, std::move(p)).first;
        }
        if (pit->second.data.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            // Not ready: keep showing the previous revision, if there is one.
            if (it != m_meshes.end() && m_device->isAvailable(it->second.uploadStamp)) {
                it->second.lastUsedFrame = m_frame;
                return &it->second;
            }
            return nullptr;
        }
        prepared = pit->second.data.get();
    } else {
        prepared = prepare(cpuMesh);
    }
    const auto& cpu = prepared->cpu;
    const std::vector<float>& vertices = prepared->vertices;
    const auto vbytes = static_cast<std::uint32_t>(vertices.size() * sizeof(float));
    const auto ibytes = static_cast<std::uint32_t>(cpu->indices.size() * sizeof(std::uint32_t));

    if (m_bytesPerFrame != 0 && m_uploadedThisFrame != 0 && m_uploadedThisFrame + vbytes + ibytes > m_bytesPerFrame) {
        ++m_throttled;   // over this frame's allowance: stays pending (async) or is prepared again next frame
        if (!m_async)
            m_pending[handle] = Pending{revision, {}};   // marks it as waiting so the engine asks for a frame
        if (it != m_meshes.end() && m_device->isAvailable(it->second.uploadStamp)) {
            it->second.lastUsedFrame = m_frame;
            return &it->second;
        }
        return nullptr;
    }
    m_uploadedThisFrame += static_cast<std::uint64_t>(vbytes) + ibytes;
    m_pending.erase(handle);

    const std::uint64_t incoming = static_cast<std::uint64_t>(vbytes) + ibytes;
    if (it != m_meshes.end()) {   // a stale copy is replaced below: it does not count against the new one
        release(it->second);
        m_meshes.erase(it);
        it = m_meshes.end();
    }
    if (!makeRoom(incoming)) {
        ++m_overBudgetUploads;
        if (!m_overBudgetWarned) {
            m_overBudgetWarned = true;
            m_log.warning("GPU memory budget exceeded: every resident mesh is in use by the current frame");
        }
    }

    rhi::Device* rhi = m_device;
    auto vb = adopt(rhi->newBuffer(rhi::Buffer::Immutable, rhi::Buffer::VertexBuffer | rhi::Buffer::StorageBuffer, vbytes));
    auto ib = adopt(rhi->newBuffer(rhi::Buffer::Immutable, rhi::Buffer::IndexBuffer | rhi::Buffer::StorageBuffer, ibytes));
    if (!vb->create() || !ib->create()) {
        m_log.error("GPU buffer creation failed for a mesh");
        return nullptr;
    }
    updates->uploadStaticBuffer(vb.get(), vertices.data());
    updates->uploadStaticBuffer(ib.get(), cpu->indices.data());
    ++m_uploads;

    GpuMesh gm;
    gm.vertexBuffer = std::move(vb);
    gm.indexBuffer = std::move(ib);
    gm.indexCount = static_cast<std::uint32_t>(cpu->indices.size());
    gm.revision = revision;
    gm.lastUsedFrame = m_frame;
    gm.bytes = static_cast<std::int64_t>(vbytes) + ibytes;
    gm.uploadStamp = m_device->recordingStamp();
    m_bytes += static_cast<std::uint64_t>(gm.bytes);
    m_shared->trackAllocation(gm.bytes);
    return &m_meshes.emplace(handle, std::move(gm)).first->second;
}

} // namespace mvx
