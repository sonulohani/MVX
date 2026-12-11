// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/imaging/ImageVolume.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mvx {

namespace {
template<class T>
T load(const std::byte* base, std::size_t index) noexcept
{
    T v;
    std::memcpy(&v, base + index * sizeof(T), sizeof(T));
    return v;
}
} // namespace

Result<std::shared_ptr<const ImageVolume>> ImageVolume::createRaw(const VolumeGeometry& geometry, VoxelType type,
                                                                  std::vector<std::byte> bytes, double slope,
                                                                  double intercept)
{
    if (auto v = geometry.validate(); !v)
        return v.error();
    if (bytes.size() != geometry.voxelCount() * bytesPerVoxel(type))
        return makeError(ErrorCode::InvalidArgument, "voxel data size does not match the geometry");
    if (!std::isfinite(slope) || slope == 0.0 || !std::isfinite(intercept))
        return makeError(ErrorCode::InvalidArgument, "rescale slope must be finite and non-zero");

    std::shared_ptr<ImageVolume> img(new ImageVolume);
    img->m_geometry = geometry;
    img->m_type = type;
    img->m_bytes = std::move(bytes);
    img->m_slope = slope;
    img->m_intercept = intercept;

    double lo = 1e300, hi = -1e300;
    const std::size_t n = static_cast<std::size_t>(geometry.voxelCount());
    const std::byte* base = img->m_bytes.data();
    for (std::size_t i = 0; i < n; ++i) {
        double s = 0;
        switch (type) {
        case VoxelType::UInt8: s = load<std::uint8_t>(base, i); break;
        case VoxelType::Int16: s = load<std::int16_t>(base, i); break;
        case VoxelType::UInt16: s = load<std::uint16_t>(base, i); break;
        case VoxelType::Float32: s = load<float>(base, i); break;
        }
        if (!std::isfinite(s))
            return makeError(ErrorCode::InvalidArgument, "voxel data contains NaN or infinity");
        lo = std::min(lo, s);
        hi = std::max(hi, s);
    }
    const double a = lo * slope + intercept, b = hi * slope + intercept;
    img->m_min = std::min(a, b);
    img->m_max = std::max(a, b);
    return std::shared_ptr<const ImageVolume>(std::move(img));
}

double ImageVolume::stored(int i, int j, int k) const noexcept
{
    const std::size_t idx = (static_cast<std::size_t>(k) * static_cast<std::size_t>(m_geometry.dims[1]) +
                             static_cast<std::size_t>(j)) *
                                static_cast<std::size_t>(m_geometry.dims[0]) +
                            static_cast<std::size_t>(i);
    const std::byte* base = m_bytes.data();
    switch (m_type) {
    case VoxelType::UInt8: return load<std::uint8_t>(base, idx);
    case VoxelType::Int16: return load<std::int16_t>(base, idx);
    case VoxelType::UInt16: return load<std::uint16_t>(base, idx);
    case VoxelType::Float32: return load<float>(base, idx);
    }
    return 0;
}

std::optional<double> ImageVolume::sample(const Vec3& patient) const noexcept
{
    const Vec3 p = m_geometry.patientToVoxel(patient);
    if (!m_geometry.containsIndex(p))
        return std::nullopt;
    const auto& d = m_geometry.dims;
    auto clampIndex = [](double v, int n) { return std::clamp(v, 0.0, static_cast<double>(n - 1)); };
    const double x = clampIndex(p.x, d[0]), y = clampIndex(p.y, d[1]), z = clampIndex(p.z, d[2]);
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y)),
              z0 = static_cast<int>(std::floor(z));
    const int x1 = std::min(x0 + 1, d[0] - 1), y1 = std::min(y0 + 1, d[1] - 1), z1 = std::min(z0 + 1, d[2] - 1);
    const double fx = x - x0, fy = y - y0, fz = z - z0;
    auto lerp = [](double a, double b, double t) { return a + (b - a) * t; };
    const double c00 = lerp(value(x0, y0, z0), value(x1, y0, z0), fx);
    const double c10 = lerp(value(x0, y1, z0), value(x1, y1, z0), fx);
    const double c01 = lerp(value(x0, y0, z1), value(x1, y0, z1), fx);
    const double c11 = lerp(value(x0, y1, z1), value(x1, y1, z1), fx);
    return lerp(lerp(c00, c10, fy), lerp(c01, c11, fy), fz);
}

ImageVolume::TextureEncoding ImageVolume::textureEncodingFor(VoxelType type) noexcept
{
    switch (type) {
    case VoxelType::UInt8: return {255.0, 0.0};
    case VoxelType::UInt16: return {65535.0, 0.0};
    case VoxelType::Int16: return {65535.0, -32768.0}; // uploaded with a +32768 bias
    case VoxelType::Float32: return {1.0, 0.0};
    }
    return {};
}

} // namespace mvx

namespace mvx {

Result<std::shared_ptr<const ImageVolume>> ImageVolume::downsampled(int factor) const
{
    if (factor < 1)
        return makeError(ErrorCode::InvalidArgument, "downsample factor must be at least 1");
    VolumeGeometry g = m_geometry;
    for (int a = 0; a < 3; ++a)
        g.dims[static_cast<std::size_t>(a)] = (m_geometry.dims[static_cast<std::size_t>(a)] + factor - 1) / factor;
    g.spacing = m_geometry.spacing * static_cast<double>(factor);
    const double shift = 0.5 * (factor - 1);
    g.origin = m_geometry.origin + m_geometry.direction[0] * (shift * m_geometry.spacing.x) +
               m_geometry.direction[1] * (shift * m_geometry.spacing.y) +
               m_geometry.direction[2] * (shift * m_geometry.spacing.z);

    const std::size_t bpv = bytesPerVoxel(m_type);
    std::vector<std::byte> out(static_cast<std::size_t>(g.voxelCount()) * bpv);
    const int nx = m_geometry.dims[0], ny = m_geometry.dims[1], nz = m_geometry.dims[2];
    std::size_t o = 0;
    for (int K = 0; K < g.dims[2]; ++K)
        for (int J = 0; J < g.dims[1]; ++J)
            for (int I = 0; I < g.dims[0]; ++I, ++o) {
                const int i0 = I * factor, j0 = J * factor, k0 = K * factor;
                const int i1 = std::min(i0 + factor, nx), j1 = std::min(j0 + factor, ny), k1 = std::min(k0 + factor, nz);
                double sum = 0;
                for (int k = k0; k < k1; ++k)
                    for (int j = j0; j < j1; ++j)
                        for (int i = i0; i < i1; ++i)
                            sum += stored(i, j, k);
                const double mean = sum / static_cast<double>((i1 - i0) * (j1 - j0) * (k1 - k0));
                std::byte* dst = out.data() + o * bpv;
                switch (m_type) {
                case VoxelType::UInt8: { const auto v = static_cast<std::uint8_t>(std::lround(mean)); std::memcpy(dst, &v, bpv); break; }
                case VoxelType::Int16: { const auto v = static_cast<std::int16_t>(std::lround(mean)); std::memcpy(dst, &v, bpv); break; }
                case VoxelType::UInt16: { const auto v = static_cast<std::uint16_t>(std::lround(mean)); std::memcpy(dst, &v, bpv); break; }
                case VoxelType::Float32: { const auto v = static_cast<float>(mean); std::memcpy(dst, &v, bpv); break; }
                }
            }
    return createRaw(g, m_type, std::move(out), m_slope, m_intercept);
}

} // namespace mvx
