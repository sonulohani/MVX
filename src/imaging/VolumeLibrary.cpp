// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/imaging/VolumeLibrary.hpp>

#include <atomic>

namespace mvx {

namespace {
std::atomic<std::uint32_t> g_nextOwner{1};
}

VolumeLibrary::VolumeLibrary() : m_owner(g_nextOwner.fetch_add(1)) {}
VolumeLibrary::~VolumeLibrary() = default;

const VolumeLibrary::Slot* VolumeLibrary::find(VolumeHandle h) const
{
    if (!h.isValid() || h.owner != m_owner || h.index >= m_slots.size())
        return nullptr;
    const Slot& s = m_slots[h.index];
    return (s.alive && s.generation == h.generation) ? &s : nullptr;
}

Result<VolumeHandle> VolumeLibrary::add(std::shared_ptr<const ImageVolume> volume)
{
    if (!volume)
        return makeError(ErrorCode::InvalidArgument, "null volume");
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
    s.volume = std::move(volume);
    s.revision = 1;
    s.alive = true;
    return VolumeHandle{index, s.generation, m_owner};
}

Result<void> VolumeLibrary::update(VolumeHandle handle, std::shared_ptr<const ImageVolume> volume)
{
    if (!volume)
        return makeError(ErrorCode::InvalidArgument, "null volume");
    std::lock_guard lock(m_mutex);
    if (!find(handle))
        return makeError(ErrorCode::InvalidHandle, "unknown or stale volume handle");
    Slot& s = m_slots[handle.index];
    s.volume = std::move(volume);
    ++s.revision;
    return {};
}

bool VolumeLibrary::remove(VolumeHandle handle)
{
    std::lock_guard lock(m_mutex);
    if (!find(handle))
        return false;
    Slot& s = m_slots[handle.index];
    s.volume.reset();
    s.alive = false;
    ++s.generation;
    m_free.push_back(handle.index);
    return true;
}

bool VolumeLibrary::contains(VolumeHandle handle) const
{
    std::lock_guard lock(m_mutex);
    return find(handle) != nullptr;
}

std::size_t VolumeLibrary::size() const
{
    std::lock_guard lock(m_mutex);
    return m_slots.size() - m_free.size();
}

std::shared_ptr<const ImageVolume> VolumeLibrary::volume(VolumeHandle handle) const
{
    std::lock_guard lock(m_mutex);
    const Slot* s = find(handle);
    return s ? s->volume : nullptr;
}

std::uint64_t VolumeLibrary::revision(VolumeHandle handle) const
{
    std::lock_guard lock(m_mutex);
    const Slot* s = find(handle);
    return s ? s->revision : 0;
}

} // namespace mvx
