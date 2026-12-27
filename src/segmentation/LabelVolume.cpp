// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/segmentation/LabelVolume.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace mvx {

namespace {

/// One pass over the voxels: distinct ids and block occupancy.
template<class T>
void scan(const T* v, const std::array<int, 3>& dims, const std::array<int, 3>& blocks,
          std::vector<std::uint8_t>& occupancy, std::vector<std::uint32_t>& present)
{
    std::unordered_set<std::uint32_t> ids;
    std::uint32_t last = 0;
    for (int k = 0; k < dims[2]; ++k) {
        for (int j = 0; j < dims[1]; ++j) {
            const std::size_t row = static_cast<std::size_t>(blocks[0]) *
                                    (static_cast<std::size_t>(j / kLabelBlockSize) +
                                     static_cast<std::size_t>(blocks[1]) * static_cast<std::size_t>(k / kLabelBlockSize));
            for (int i = 0; i < dims[0]; ++i, ++v) {
                const std::uint32_t id = static_cast<std::uint32_t>(*v);
                if (id == 0)
                    continue;
                occupancy[row + static_cast<std::size_t>(i / kLabelBlockSize)] = 1;
                if (id != last) { // runs are long: most voxels never reach the set
                    last = id;
                    if (ids.size() < LabelVolume::kMaxPresentLabels)
                        ids.insert(id);
                }
            }
        }
    }
    present.assign(ids.begin(), ids.end());
    std::sort(present.begin(), present.end());
}

} // namespace

Result<std::shared_ptr<const LabelVolume>> LabelVolume::createRaw(const VolumeGeometry& geometry, LabelType type,
                                                                  std::vector<std::byte> bytes)
{
    if (auto ok = geometry.validate(); !ok)
        return ok.error();
    if (bytes.size() != geometry.voxelCount() * bytesPerLabel(type))
        return makeError(ErrorCode::InvalidArgument, "label data does not match the geometry");
    std::shared_ptr<LabelVolume> v(new LabelVolume);
    v->m_geometry = geometry;
    v->m_type = type;
    v->m_bytes = std::move(bytes);
    for (std::size_t a = 0; a < 3; ++a)
        v->m_occupancyDims[a] = (geometry.dims[a] + kLabelBlockSize - 1) / kLabelBlockSize;
    v->m_occupancy.assign(static_cast<std::size_t>(v->m_occupancyDims[0]) * static_cast<std::size_t>(v->m_occupancyDims[1]) *
                              static_cast<std::size_t>(v->m_occupancyDims[2]),
                          0);
    const std::byte* data = v->m_bytes.data(); // vector storage is suitably aligned for uint32
    switch (type) {
    case LabelType::UInt8:
        scan(reinterpret_cast<const std::uint8_t*>(data), geometry.dims, v->m_occupancyDims, v->m_occupancy, v->m_present);
        break;
    case LabelType::UInt16:
        scan(reinterpret_cast<const std::uint16_t*>(data), geometry.dims, v->m_occupancyDims, v->m_occupancy, v->m_present);
        break;
    case LabelType::UInt32:
        scan(reinterpret_cast<const std::uint32_t*>(data), geometry.dims, v->m_occupancyDims, v->m_occupancy, v->m_present);
        break;
    }
    return std::shared_ptr<const LabelVolume>(std::move(v));
}

std::uint32_t LabelVolume::label(int i, int j, int k) const noexcept
{
    const std::size_t at = static_cast<std::size_t>(i) +
                           static_cast<std::size_t>(m_geometry.dims[0]) *
                               (static_cast<std::size_t>(j) +
                                static_cast<std::size_t>(m_geometry.dims[1]) * static_cast<std::size_t>(k));
    switch (m_type) {
    case LabelType::UInt8: return static_cast<std::uint8_t>(m_bytes[at]);
    case LabelType::UInt16: {
        std::uint16_t v;
        std::memcpy(&v, m_bytes.data() + 2 * at, 2);
        return v;
    }
    case LabelType::UInt32: {
        std::uint32_t v;
        std::memcpy(&v, m_bytes.data() + 4 * at, 4);
        return v;
    }
    }
    return 0;
}

std::optional<std::uint32_t> LabelVolume::labelAt(const Vec3& patient) const noexcept
{
    const Vec3 ijk = m_geometry.patientToVoxel(patient);
    if (!m_geometry.containsIndex(ijk))
        return std::nullopt;
    const auto nearest = [](double v, int n) { return std::clamp(static_cast<int>(std::floor(v + 0.5)), 0, n - 1); };
    return label(nearest(ijk.x, m_geometry.dims[0]), nearest(ijk.y, m_geometry.dims[1]),
                 nearest(ijk.z, m_geometry.dims[2]));
}

} // namespace mvx
