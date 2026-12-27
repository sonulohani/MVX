// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include <mvx/core/Handle.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/segmentation/Export.hpp>
#include <mvx/segmentation/LabelTable.hpp>
#include <mvx/segmentation/LabelVolume.hpp>

namespace mvx {

/// A consistent view of one label map: immutable voxels and table, and the revision of each. Holding it keeps the
/// data alive whatever the library does afterwards.
struct LabelSnapshot {
    std::shared_ptr<const LabelVolume> volume;
    std::shared_ptr<const LabelTable> table;
    std::uint64_t revision = 0;      ///< of the voxels; bumped by update()
    std::uint64_t tableRevision = 0; ///< of the labels; bumped by setLabels()/setLabel()/removeLabel()

    explicit operator bool() const noexcept { return volume != nullptr; }
};

class ILabelVolumeProvider {
public:
    virtual ~ILabelVolumeProvider() = default;
    /// An empty snapshot if the handle is not (or no longer) known.
    [[nodiscard]] virtual LabelSnapshot snapshot(LabelVolumeHandle handle) const = 0;
};

/// Thread-safe store of label maps addressed by generational handles (the label counterpart of VolumeLibrary).
/// Voxels and labels are revised separately, so changing a colour or hiding a structure does not re-upload voxels.
class MVX_SEGMENTATION_EXPORT LabelVolumeLibrary final : public ILabelVolumeProvider {
public:
    LabelVolumeLibrary();
    ~LabelVolumeLibrary() override;

    [[nodiscard]] Result<LabelVolumeHandle> add(std::shared_ptr<const LabelVolume> volume, LabelTable table = {});
    [[nodiscard]] Result<void> update(LabelVolumeHandle handle, std::shared_ptr<const LabelVolume> volume);
    [[nodiscard]] Result<void> setLabels(LabelVolumeHandle handle, LabelTable table);
    /// Adds or replaces one label.
    [[nodiscard]] Result<void> setLabel(LabelVolumeHandle handle, SegmentationLabel label);
    [[nodiscard]] Result<void> removeLabel(LabelVolumeHandle handle, std::uint32_t id);
    [[nodiscard]] bool remove(LabelVolumeHandle handle);
    [[nodiscard]] bool contains(LabelVolumeHandle handle) const;
    [[nodiscard]] std::size_t size() const;

    [[nodiscard]] LabelSnapshot snapshot(LabelVolumeHandle handle) const override;

private:
    struct Slot {
        LabelSnapshot data;
        std::uint32_t generation = 1;
        bool alive = false;
    };
    [[nodiscard]] Slot* find(LabelVolumeHandle h); // requires m_mutex held
    [[nodiscard]] const Slot* find(LabelVolumeHandle h) const;

    mutable std::mutex m_mutex;
    std::vector<Slot> m_slots;
    std::vector<std::uint32_t> m_free;
    std::uint32_t m_owner;
    std::uint64_t m_revisions = 0; ///< library-wide, so a revision never repeats for a reused slot
};

} // namespace mvx
