// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <vector>

#include <mvx/core/Result.hpp>
#include <mvx/imaging/Export.hpp>
#include <mvx/imaging/VolumeGeometry.hpp>

namespace mvx {

enum class VoxelType { UInt8, Int16, UInt16, Float32 };

[[nodiscard]] constexpr std::size_t bytesPerVoxel(VoxelType t) noexcept
{
    switch (t) {
    case VoxelType::UInt8: return 1;
    case VoxelType::Int16:
    case VoxelType::UInt16: return 2;
    case VoxelType::Float32: return 4;
    }
    return 0;
}

template<class T> struct VoxelTypeOf;
template<> struct VoxelTypeOf<std::uint8_t> { static constexpr VoxelType value = VoxelType::UInt8; };
template<> struct VoxelTypeOf<std::int16_t> { static constexpr VoxelType value = VoxelType::Int16; };
template<> struct VoxelTypeOf<std::uint16_t> { static constexpr VoxelType value = VoxelType::UInt16; };
template<> struct VoxelTypeOf<float> { static constexpr VoxelType value = VoxelType::Float32; };

/// An immutable scalar 3D image: geometry, voxels (x fastest, then y, then z) and
/// the linear map from stored values to physical values
/// (`physical = stored * rescaleSlope + rescaleIntercept`, e.g. Hounsfield units).
class MVX_IMAGING_EXPORT ImageVolume {
public:
    /// Takes ownership of `voxels`; size must equal the geometry's voxel count.
    template<class T>
    [[nodiscard]] static Result<std::shared_ptr<const ImageVolume>>
    create(const VolumeGeometry& geometry, std::vector<T> voxels, double rescaleSlope = 1.0,
           double rescaleIntercept = 0.0)
    {
        static_assert(std::is_arithmetic_v<T>, "unsupported voxel type");
        constexpr VoxelType type = VoxelTypeOf<T>::value;
        std::vector<std::byte> bytes(voxels.size() * sizeof(T));
        std::memcpy(bytes.data(), voxels.data(), bytes.size());
        return createRaw(geometry, type, std::move(bytes), rescaleSlope, rescaleIntercept);
    }
    [[nodiscard]] static Result<std::shared_ptr<const ImageVolume>>
    createRaw(const VolumeGeometry& geometry, VoxelType type, std::vector<std::byte> bytes,
              double rescaleSlope = 1.0, double rescaleIntercept = 0.0);

    [[nodiscard]] const VolumeGeometry& geometry() const noexcept { return m_geometry; }
    [[nodiscard]] VoxelType type() const noexcept { return m_type; }
    [[nodiscard]] double rescaleSlope() const noexcept { return m_slope; }
    [[nodiscard]] double rescaleIntercept() const noexcept { return m_intercept; }
    [[nodiscard]] std::span<const std::byte> bytes() const noexcept { return m_bytes; }
    [[nodiscard]] std::int64_t byteSize() const noexcept { return static_cast<std::int64_t>(m_bytes.size()); }

    /// Stored value at integer indices (must be inside the grid).
    [[nodiscard]] double stored(int i, int j, int k) const noexcept;
    /// Physical value at integer indices.
    [[nodiscard]] double value(int i, int j, int k) const noexcept { return stored(i, j, k) * m_slope + m_intercept; }
    /// Trilinear physical value at a patient position, or nullopt outside the volume box.
    /// Samples between the box edge and the outermost voxel centres clamp to the edge voxel.
    [[nodiscard]] std::optional<double> sample(const Vec3& patient) const noexcept;

    /// Physical value range of the data.
    [[nodiscard]] double minValue() const noexcept { return m_min; }
    [[nodiscard]] double maxValue() const noexcept { return m_max; }

    /// Box-averaged copy with `factor` times fewer voxels along every axis (same voxel type, rescale and
    /// frame). Spacing is multiplied by `factor`, dims become ceil(n / factor), and the origin is shifted so the
    /// centres of full blocks stay where they were; a partial block at the far edge is averaged over the
    /// voxels it has, so the box grows by at most factor-1 voxels there. factor 1 returns a copy.
    [[nodiscard]] Result<std::shared_ptr<const ImageVolume>> downsampled(int factor) const;

    /// Mapping of normalised texture values to stored values for GPU uploads:
    /// `stored = texel * scale + offset` (integer types are normalised by their range).
    struct TextureEncoding {
        double scale = 1.0;
        double offset = 0.0;
    };
    [[nodiscard]] TextureEncoding textureEncoding() const noexcept { return textureEncodingFor(m_type); }
    [[nodiscard]] static TextureEncoding textureEncodingFor(VoxelType type) noexcept;

private:
    ImageVolume() = default;

    VolumeGeometry m_geometry;
    VoxelType m_type = VoxelType::UInt8;
    std::vector<std::byte> m_bytes;
    double m_slope = 1.0, m_intercept = 0.0;
    double m_min = 0.0, m_max = 0.0;
};

} // namespace mvx
