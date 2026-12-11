// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/geometry/MeshProvider.hpp>

#include <atomic>

namespace mvx {

namespace {
std::atomic<std::uint32_t> g_nextOwner{1};
}

MeshLibrary::MeshLibrary() : m_owner(g_nextOwner.fetch_add(1)) {}
MeshLibrary::~MeshLibrary() = default;

const MeshLibrary::Slot* MeshLibrary::find(MeshHandle h) const
{
    if (!h.isValid() || h.owner != m_owner || h.index >= m_slots.size())
        return nullptr;
    const Slot& s = m_slots[h.index];
    return (s.alive && s.generation == h.generation) ? &s : nullptr;
}

Result<MeshHandle> MeshLibrary::add(TriangleMesh mesh)
{
    return add(std::make_shared<const TriangleMesh>(std::move(mesh)));
}

Result<MeshHandle> MeshLibrary::add(std::shared_ptr<const TriangleMesh> mesh)
{
    if (!mesh)
        return makeError(ErrorCode::InvalidArgument, "null mesh");
    if (auto v = mesh->validate(); !v)
        return v.error();
    std::lock_guard lock(m_mutex);
    std::uint32_t index;
    if (!m_free.empty()) {
        index = m_free.back();
        m_free.pop_back();
    } else {
        index = static_cast<std::uint32_t>(m_slots.size());
        m_slots.emplace_back();
    }
    Slot& s = m_slots[index];
    s.mesh = std::move(mesh);
    s.revision = 1;
    s.alive = true;
    return MeshHandle{index, s.generation, m_owner};
}

Result<void> MeshLibrary::update(MeshHandle handle, std::shared_ptr<const TriangleMesh> mesh)
{
    if (!mesh)
        return makeError(ErrorCode::InvalidArgument, "null mesh");
    if (auto v = mesh->validate(); !v)
        return v.error();
    std::lock_guard lock(m_mutex);
    if (!find(handle))
        return makeError(ErrorCode::InvalidHandle, "unknown or stale mesh handle");
    Slot& s = m_slots[handle.index];
    s.mesh = std::move(mesh);
    ++s.revision;
    return {};
}

bool MeshLibrary::remove(MeshHandle handle)
{
    std::lock_guard lock(m_mutex);
    if (!find(handle))
        return false;
    Slot& s = m_slots[handle.index];
    s.mesh.reset();
    s.alive = false;
    ++s.generation;
    m_free.push_back(handle.index);
    return true;
}

bool MeshLibrary::contains(MeshHandle handle) const
{
    std::lock_guard lock(m_mutex);
    return find(handle) != nullptr;
}

std::size_t MeshLibrary::size() const
{
    std::lock_guard lock(m_mutex);
    return m_slots.size() - m_free.size();
}

std::shared_ptr<const TriangleMesh> MeshLibrary::mesh(MeshHandle handle) const
{
    std::lock_guard lock(m_mutex);
    const Slot* s = find(handle);
    return s ? s->mesh : nullptr;
}

std::uint64_t MeshLibrary::revision(MeshHandle handle) const
{
    std::lock_guard lock(m_mutex);
    const Slot* s = find(handle);
    return s ? s->revision : 0;
}

} // namespace mvx
