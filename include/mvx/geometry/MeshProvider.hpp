// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>

#include <mvx/core/Handle.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/geometry/Export.hpp>
#include <mvx/geometry/TriangleMesh.hpp>

namespace mvx {

/// Application-implementable source of mesh data. MVX never assumes how or
/// where meshes are stored.
///
/// Contract: methods may be called from the thread that owns the scene and
/// from the render-owning thread, so implementations must be thread-safe. A
/// returned mesh is immutable; a changed mesh is published under a higher
/// revision.
class IMeshProvider {
public:
    virtual ~IMeshProvider() = default;
    /// nullptr if the handle is not (or no longer) known to this provider.
    [[nodiscard]] virtual std::shared_ptr<const TriangleMesh> mesh(MeshHandle handle) const = 0;
    /// Monotonic per-handle revision; 0 for unknown handles.
    [[nodiscard]] virtual std::uint64_t revision(MeshHandle handle) const = 0;
};

/// Default provider: an in-memory, thread-safe mesh store.
class MVX_GEOMETRY_EXPORT MeshLibrary final : public IMeshProvider {
public:
    MeshLibrary();
    ~MeshLibrary() override;

    /// Validates and stores a mesh. Fails with InvalidArgument for malformed data.
    [[nodiscard]] Result<MeshHandle> add(std::shared_ptr<const TriangleMesh> mesh);
    [[nodiscard]] Result<MeshHandle> add(TriangleMesh mesh);
    /// Publishes new content for an existing handle (revision + 1).
    [[nodiscard]] Result<void> update(MeshHandle handle, std::shared_ptr<const TriangleMesh> mesh);
    /// Removes the mesh; the handle (and any copy of it) becomes stale.
    [[nodiscard]] bool remove(MeshHandle handle);
    [[nodiscard]] bool contains(MeshHandle handle) const;
    [[nodiscard]] std::size_t size() const;

    [[nodiscard]] std::shared_ptr<const TriangleMesh> mesh(MeshHandle handle) const override;
    [[nodiscard]] std::uint64_t revision(MeshHandle handle) const override;

private:
    struct Slot {
        std::shared_ptr<const TriangleMesh> mesh;
        std::uint64_t revision = 0;
        std::uint32_t generation = 1;
        bool alive = false;
    };
    [[nodiscard]] const Slot* find(MeshHandle h) const; // requires m_mutex held

    mutable std::mutex m_mutex;
    std::vector<Slot> m_slots;
    std::vector<std::uint32_t> m_free;
    std::uint32_t m_owner;
};

} // namespace mvx
