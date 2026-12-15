// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <future>
#include <memory>
#include <mutex>
#include <unordered_map>

#include <mvx/core/Logger.hpp>
#include <mvx/geometry/MeshProvider.hpp>
#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/rendering/Export.hpp>

namespace mvx {

/// GPU copy of a TriangleMesh: interleaved position+normal vertices and 32-bit indices.
struct GpuMesh {
    RhiPtr<rhi::Buffer> vertexBuffer;
    RhiPtr<rhi::Buffer> indexBuffer;
    std::uint32_t indexCount = 0;
    std::uint64_t revision = 0;
    std::uint64_t lastUsedFrame = 0;
    std::int64_t bytes = 0;
    rhi::Device::RecordingStamp uploadStamp;   ///< where the upload was recorded (see rhi::Device::isAvailable)
};

/// Shares one GPU mesh among all views/renderers. Keyed by MeshHandle and the
/// provider's revision: unchanged data is uploaded exactly once.
///
/// One cache serves every Engine that sits on the same device and uses the same mesh provider (EngineBuilder
/// obtains it from the device's SharedGpuResources), so N views hold one copy of each mesh. The first view that
/// needs a mesh records the upload into its frame; other views use it once that recording is ordered before
/// theirs (rhi::Device::isAvailable) - acquire() returns nullptr and counts a deferral otherwise.
/// Thread-safety: the table is mutex protected. A returned pointer stays valid until the entry is replaced
/// (revision change), evicted or released, which only happens inside acquire()/beginFrame()/releaseAll(); views
/// on different threads must not interleave frames (the rhi::Device is single-threaded anyway).
class MVX_RENDERING_EXPORT GpuMeshCache {
public:
    GpuMeshCache(GraphicsContext& graphics, std::shared_ptr<IMeshProvider> provider, Log log = {});
    ~GpuMeshCache();
    GpuMeshCache(const GpuMeshCache&) = delete;
    GpuMeshCache& operator=(const GpuMeshCache&) = delete;

    /// Frames a mesh may stay unused before it is evicted.
    void setEvictionAge(std::uint64_t frames) noexcept { m_evictionAge = frames; }
    /// Opt-in upload pipelining (both off by default, which uploads everything the frame needs at once).
    /// `asyncPreparation`: the interleaved vertex data (and generated normals) are built on a worker thread; until
    /// it is ready the mesh is simply not drawn (acquire() returns nullptr, or the previous revision while a mesh
    /// is being replaced) and pendingCount() tells the engine to ask for another frame.
    /// `bytesPerFrame` (0 = unlimited): upload at most this many bytes of new meshes per frame - at least one mesh
    /// is always uploaded so large meshes make progress; the rest wait for later frames (throttledCount()).
    void setUploadPolicy(bool asyncPreparation, std::uint64_t bytesPerFrame) noexcept;
    /// Meshes whose data is being prepared or is waiting for upload budget: the view is incomplete until 0.
    [[nodiscard]] std::size_t pendingCount() const noexcept;
    /// Times acquire() postponed an upload because of the per-frame byte limit.
    [[nodiscard]] std::uint64_t throttledCount() const noexcept;
    /// Frame clock for eviction. Views of a shared cache each count their own frames; the highest one wins.
    void beginFrame(std::uint64_t frameIndex);

    /// Returns the resident GPU mesh, uploading (via `updates`) when absent or
    /// stale. nullptr for unknown/empty meshes, and while another view's upload is not yet usable here.
    [[nodiscard]] const GpuMesh* acquire(MeshHandle handle, rhi::ResourceUpdateBatch* updates);

    void releaseAll();
    [[nodiscard]] std::size_t residentCount() const noexcept;
    [[nodiscard]] std::uint64_t residentBytes() const noexcept;
    /// Total number of mesh uploads performed (tests verify no per-frame re-upload).
    [[nodiscard]] std::uint64_t uploadCount() const noexcept;
    /// Meshes dropped to stay within the device's GPU memory budget (age-based evictions are not counted).
    [[nodiscard]] std::uint64_t budgetEvictionCount() const noexcept;
    /// Uploads that went over the budget because nothing else could be evicted.
    [[nodiscard]] std::uint64_t overBudgetUploadCount() const noexcept;
    /// Times acquire() withheld a mesh because the upload by another view was not usable yet.
    [[nodiscard]] std::uint64_t deferredCount() const noexcept;

private:
    struct Prepared {
        std::vector<float> vertices;   ///< position + normal, interleaved
        std::shared_ptr<const TriangleMesh> cpu;
    };
    struct Pending {
        std::uint64_t revision = 0;
        std::shared_future<std::shared_ptr<Prepared>> data;
    };
    [[nodiscard]] static std::shared_ptr<Prepared> prepare(std::shared_ptr<const TriangleMesh> cpu);
    void release(GpuMesh& mesh);   // m_mutex held
    /// Evicts least-recently-used meshes not used in the current frame until `incoming` more bytes fit the budget.
    /// Returns false when they still do not. m_mutex held.
    bool makeRoom(std::uint64_t incoming);

    std::shared_ptr<SharedGpuResources> m_shared;   // first: outlives the buffers below
    rhi::Device* m_device = nullptr;
    std::shared_ptr<IMeshProvider> m_provider;
    Log m_log;
    mutable std::mutex m_mutex;
    std::unordered_map<MeshHandle, GpuMesh> m_meshes;
    std::uint64_t m_frame = 0;
    std::uint64_t m_evictionAge = 600;
    std::uint64_t m_bytes = 0;
    std::uint64_t m_uploads = 0;
    std::uint64_t m_deferred = 0;
    std::uint64_t m_budgetEvictions = 0;
    std::uint64_t m_overBudgetUploads = 0;
    bool m_overBudgetWarned = false;
    bool m_async = false;
    std::uint64_t m_bytesPerFrame = 0;
    std::uint64_t m_uploadedThisFrame = 0;
    std::uint64_t m_throttled = 0;
    std::unordered_map<MeshHandle, Pending> m_pending;
};

} // namespace mvx
