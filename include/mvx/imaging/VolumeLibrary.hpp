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
#include <mvx/imaging/Export.hpp>
#include <mvx/imaging/ImageVolume.hpp>

namespace mvx {

class IVolumeProvider {
public:
    virtual ~IVolumeProvider() = default;
    /// nullptr if the handle is not (or no longer) known.
    [[nodiscard]] virtual std::shared_ptr<const ImageVolume> volume(VolumeHandle handle) const = 0;
    /// Monotonic per-handle revision; 0 for unknown handles.
    [[nodiscard]] virtual std::uint64_t revision(VolumeHandle handle) const = 0;
};

/// Thread-safe store of image volumes addressed by generational handles
/// (the volume counterpart of MeshLibrary).
class MVX_IMAGING_EXPORT VolumeLibrary final : public IVolumeProvider {
public:
    VolumeLibrary();
    ~VolumeLibrary() override;

    [[nodiscard]] Result<VolumeHandle> add(std::shared_ptr<const ImageVolume> volume);
    [[nodiscard]] Result<void> update(VolumeHandle handle, std::shared_ptr<const ImageVolume> volume);
    [[nodiscard]] bool remove(VolumeHandle handle);
    [[nodiscard]] bool contains(VolumeHandle handle) const;
    [[nodiscard]] std::size_t size() const;

    [[nodiscard]] std::shared_ptr<const ImageVolume> volume(VolumeHandle handle) const override;
    [[nodiscard]] std::uint64_t revision(VolumeHandle handle) const override;

private:
    struct Slot {
        std::shared_ptr<const ImageVolume> volume;
        std::uint64_t revision = 0;
        std::uint32_t generation = 1;
        bool alive = false;
    };
    [[nodiscard]] const Slot* find(VolumeHandle h) const; // requires m_mutex held

    mutable std::mutex m_mutex;
    std::vector<Slot> m_slots;
    std::vector<std::uint32_t> m_free;
    std::uint32_t m_owner;
};

} // namespace mvx
