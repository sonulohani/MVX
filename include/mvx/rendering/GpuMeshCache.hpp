// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <memory>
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
};

/// Shares one GPU mesh among all views/renderers. Keyed by MeshHandle and the
/// provider's revision: unchanged data is uploaded exactly once.
/// Thread affinity: the render-owning thread.
class MVX_RENDERING_EXPORT GpuMeshCache {
public:
    GpuMeshCache(GraphicsContext& graphics, std::shared_ptr<IMeshProvider> provider, Log log = {});
    ~GpuMeshCache();
    GpuMeshCache(const GpuMeshCache&) = delete;
    GpuMeshCache& operator=(const GpuMeshCache&) = delete;

    /// Frames a mesh may stay unused before it is evicted.
    void setEvictionAge(std::uint64_t frames) noexcept { m_evictionAge = frames; }
    void beginFrame(std::uint64_t frameIndex);

    /// Returns the resident GPU mesh, uploading (via `updates`) when absent or
    /// stale. nullptr for unknown/empty meshes.
    [[nodiscard]] const GpuMesh* acquire(MeshHandle handle, rhi::ResourceUpdateBatch* updates);

    void releaseAll();
    [[nodiscard]] std::size_t residentCount() const noexcept { return m_meshes.size(); }
    [[nodiscard]] std::uint64_t residentBytes() const noexcept { return m_bytes; }
    /// Total number of mesh uploads performed (tests verify no per-frame re-upload).
    [[nodiscard]] std::uint64_t uploadCount() const noexcept { return m_uploads; }

private:
    void release(GpuMesh& mesh);

    GraphicsContext& m_graphics;
    std::shared_ptr<IMeshProvider> m_provider;
    Log m_log;
    std::unordered_map<MeshHandle, GpuMesh> m_meshes;
    std::uint64_t m_frame = 0;
    std::uint64_t m_evictionAge = 600;
    std::uint64_t m_bytes = 0;
    std::uint64_t m_uploads = 0;
};

} // namespace mvx
