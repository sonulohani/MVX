// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/segmentation/LabelVolumeLibrary.hpp>

#include <atomic>

namespace mvx {

namespace {
std::atomic<std::uint32_t> g_nextOwner{1};
}

LabelVolumeLibrary::LabelVolumeLibrary() : m_owner(g_nextOwner.fetch_add(1)) {}
LabelVolumeLibrary::~LabelVolumeLibrary() = default;

const LabelVolumeLibrary::Slot* LabelVolumeLibrary::find(LabelVolumeHandle h) const
{
    if (!h.isValid() || h.owner != m_owner || h.index >= m_slots.size())
        return nullptr;
    const Slot& s = m_slots[h.index];
    return (s.alive && s.generation == h.generation) ? &s : nullptr;
}

LabelVolumeLibrary::Slot* LabelVolumeLibrary::find(LabelVolumeHandle h)
{
    return const_cast<Slot*>(std::as_const(*this).find(h));
}

Result<LabelVolumeHandle> LabelVolumeLibrary::add(std::shared_ptr<const LabelVolume> volume, LabelTable table)
{
    if (!volume)
        return makeError(ErrorCode::InvalidArgument, "null label volume");
    auto shared = std::make_shared<const LabelTable>(std::move(table));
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
    s.data = {std::move(volume), std::move(shared), ++m_revisions, ++m_revisions};
    s.alive = true;
    return LabelVolumeHandle{index, s.generation, m_owner};
}

Result<void> LabelVolumeLibrary::update(LabelVolumeHandle handle, std::shared_ptr<const LabelVolume> volume)
{
    if (!volume)
        return makeError(ErrorCode::InvalidArgument, "null label volume");
    std::lock_guard lock(m_mutex);
    Slot* s = find(handle);
    if (!s)
        return makeError(ErrorCode::InvalidHandle, "unknown or stale label volume handle");
    s->data.volume = std::move(volume);
    s->data.revision = ++m_revisions;
    return {};
}

Result<void> LabelVolumeLibrary::setLabels(LabelVolumeHandle handle, LabelTable table)
{
    auto shared = std::make_shared<const LabelTable>(std::move(table));
    std::lock_guard lock(m_mutex);
    Slot* s = find(handle);
    if (!s)
        return makeError(ErrorCode::InvalidHandle, "unknown or stale label volume handle");
    s->data.table = std::move(shared);
    s->data.tableRevision = ++m_revisions;
    return {};
}

Result<void> LabelVolumeLibrary::setLabel(LabelVolumeHandle handle, SegmentationLabel label)
{
    std::lock_guard lock(m_mutex);
    Slot* s = find(handle);
    if (!s)
        return makeError(ErrorCode::InvalidHandle, "unknown or stale label volume handle");
    if (label.id == 0)
        return makeError(ErrorCode::InvalidArgument, "label 0 is the background");
    auto table = std::make_shared<LabelTable>(*s->data.table);
    table->set(std::move(label));
    s->data.table = std::move(table);
    s->data.tableRevision = ++m_revisions;
    return {};
}

Result<void> LabelVolumeLibrary::removeLabel(LabelVolumeHandle handle, std::uint32_t id)
{
    std::lock_guard lock(m_mutex);
    Slot* s = find(handle);
    if (!s)
        return makeError(ErrorCode::InvalidHandle, "unknown or stale label volume handle");
    auto table = std::make_shared<LabelTable>(*s->data.table);
    if (!table->remove(id))
        return makeError(ErrorCode::InvalidArgument, "no such label");
    s->data.table = std::move(table);
    s->data.tableRevision = ++m_revisions;
    return {};
}

bool LabelVolumeLibrary::remove(LabelVolumeHandle handle)
{
    std::lock_guard lock(m_mutex);
    Slot* s = find(handle);
    if (!s)
        return false;
    s->data = {};
    s->alive = false;
    ++s->generation;
    m_free.push_back(handle.index);
    return true;
}

bool LabelVolumeLibrary::contains(LabelVolumeHandle handle) const
{
    std::lock_guard lock(m_mutex);
    return find(handle) != nullptr;
}

std::size_t LabelVolumeLibrary::size() const
{
    std::lock_guard lock(m_mutex);
    return m_slots.size() - m_free.size();
}

LabelSnapshot LabelVolumeLibrary::snapshot(LabelVolumeHandle handle) const
{
    std::lock_guard lock(m_mutex);
    const Slot* s = find(handle);
    return s ? s->data : LabelSnapshot{};
}

} // namespace mvx
