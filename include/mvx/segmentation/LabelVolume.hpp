// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Label maps (docs/segmentation.md): an immutable 3D grid of unsigned integer label ids on a VolumeGeometry of its
// own. Id 0 is background. A label map is registered to its source image through patient space, not through voxel
// indices, so the two may differ in size, spacing, orientation and origin.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <vector>

#include <mvx/core/Result.hpp>
#include <mvx/imaging/VolumeGeometry.hpp>
#include <mvx/segmentation/Export.hpp>

namespace mvx {

enum class LabelType : std::uint8_t { UInt8, UInt16, UInt32 };

[[nodiscard]] constexpr std::size_t bytesPerLabel(LabelType t) noexcept
{
    return t == LabelType::UInt8 ? 1 : t == LabelType::UInt16 ? 2 : 4;
}

/// Edge length in voxels of the blocks of LabelVolume::occupancy().
inline constexpr int kLabelBlockSize = 8;

/// An immutable snapshot of a label map (x fastest, then y, then z).
class MVX_SEGMENTATION_EXPORT LabelVolume {
public:
    /// Takes ownership of `voxels` (std::uint8_t, std::uint16_t or std::uint32_t); its size must equal the
    /// geometry's voxel count.
    template<class T>
    [[nodiscard]] static Result<std::shared_ptr<const LabelVolume>> create(const VolumeGeometry& geometry,
                                                                           const std::vector<T>& voxels)
    {
        static_assert(std::is_same_v<T, std::uint8_t> || std::is_same_v<T, std::uint16_t> ||
                          std::is_same_v<T, std::uint32_t>,
                      "label voxels are uint8_t, uint16_t or uint32_t");
        const LabelType type = sizeof(T) == 1 ? LabelType::UInt8 : sizeof(T) == 2 ? LabelType::UInt16 : LabelType::UInt32;
        std::vector<std::byte> bytes(voxels.size() * sizeof(T));
        std::memcpy(bytes.data(), voxels.data(), bytes.size());
        return createRaw(geometry, type, std::move(bytes));
    }
    [[nodiscard]] static Result<std::shared_ptr<const LabelVolume>> createRaw(const VolumeGeometry& geometry,
                                                                              LabelType type,
                                                                              std::vector<std::byte> bytes);

    [[nodiscard]] const VolumeGeometry& geometry() const noexcept { return m_geometry; }
    [[nodiscard]] LabelType type() const noexcept { return m_type; }
    [[nodiscard]] std::span<const std::byte> bytes() const noexcept { return m_bytes; }
    [[nodiscard]] std::int64_t byteSize() const noexcept { return static_cast<std::int64_t>(m_bytes.size()); }

    /// The label at integer indices (must be inside the grid).
    [[nodiscard]] std::uint32_t label(int i, int j, int k) const noexcept;
    /// The label of the voxel nearest to a patient position (in the frame of geometry()), or nullopt outside the
    /// box. Labels are never interpolated.
    [[nodiscard]] std::optional<std::uint32_t> labelAt(const Vec3& patient) const noexcept;

    /// The distinct non-zero ids in the data, ascending (at most kMaxPresentLabels are collected).
    [[nodiscard]] const std::vector<std::uint32_t>& presentLabels() const noexcept { return m_present; }
    static constexpr std::size_t kMaxPresentLabels = 65536;

    /// One byte per block of kLabelBlockSize^3 voxels: 1 when the block holds a non-zero label. Renderers use it
    /// to skip background.
    [[nodiscard]] const std::vector<std::uint8_t>& occupancy() const noexcept { return m_occupancy; }
    [[nodiscard]] std::array<int, 3> occupancyDims() const noexcept { return m_occupancyDims; }

private:
    LabelVolume() = default;

    VolumeGeometry m_geometry;
    LabelType m_type = LabelType::UInt8;
    std::vector<std::byte> m_bytes;
    std::vector<std::uint32_t> m_present;
    std::vector<std::uint8_t> m_occupancy;
    std::array<int, 3> m_occupancyDims{};
};

} // namespace mvx
