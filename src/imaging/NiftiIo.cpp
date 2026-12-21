// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/imaging/NiftiIo.hpp>
#include <mvx/core/Profiler.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

#include "FileUtil.hpp"
#include "Inflate.hpp"

namespace mvx {

namespace {

using Bytes = std::vector<std::uint8_t>;

Error fail(const std::string& what)
{
    return makeError(ErrorCode::InvalidArgument, "NIfTI: " + what);
}

template<class T>
T loadSwapped(const std::uint8_t* p, bool swap)
{
    std::uint8_t b[sizeof(T)];
    std::memcpy(b, p, sizeof(T));
    if (swap)
        std::reverse(b, b + sizeof(T));
    T v;
    std::memcpy(&v, b, sizeof(T));
    return v;
}

enum class Dt { U8, I8, I16, U16, I32, U32, I64, U64, F32, F64 };

std::size_t sizeOf(Dt t)
{
    switch (t) {
    case Dt::U8:
    case Dt::I8: return 1;
    case Dt::I16:
    case Dt::U16: return 2;
    case Dt::I32:
    case Dt::U32:
    case Dt::F32: return 4;
    case Dt::I64:
    case Dt::U64:
    case Dt::F64: return 8;
    }
    return 0;
}

bool parseDatatype(int code, Dt& out)
{
    switch (code) {
    case 2: out = Dt::U8; return true;
    case 4: out = Dt::I16; return true;
    case 8: out = Dt::I32; return true;
    case 16: out = Dt::F32; return true;
    case 64: out = Dt::F64; return true;
    case 256: out = Dt::I8; return true;
    case 512: out = Dt::U16; return true;
    case 768: out = Dt::U32; return true;
    case 1024: out = Dt::I64; return true;
    case 1280: out = Dt::U64; return true;
    default: return false;
    }
}

constexpr std::size_t kHeader1 = 348, kHeader2 = 540;

struct Header {
    bool swap = false;
    bool v2 = false;
    std::size_t headerSize = 0;
    int ndim = 0;
    std::array<std::int64_t, 8> dim{};
    Dt type = Dt::U8;
    std::array<double, 8> pixdim{};
    std::uint64_t voxOffset = 0;
    double slope = 1.0, intercept = 0.0;
    int qformCode = 0, sformCode = 0;
    double quat[3]{}, qoffset[3]{};
    double srow[3][4]{};
    int units = 0;

    std::array<int, 3> dims{1, 1, 1};
    std::uint64_t voxelCount() const
    {
        return static_cast<std::uint64_t>(dims[0]) * static_cast<std::uint64_t>(dims[1]) *
               static_cast<std::uint64_t>(dims[2]);
    }
    std::uint64_t dataEnd() const { return voxOffset + voxelCount() * sizeOf(type); }
};

Result<Header> parseHeader(const std::uint8_t* d, std::size_t size)
{
    if (size < kHeader1)
        return fail("file is too short to be a NIfTI file");
    Header h;
    const std::int32_t native = loadSwapped<std::int32_t>(d, false);
    const std::int32_t swapped = loadSwapped<std::int32_t>(d, true);
    if (native == static_cast<std::int32_t>(kHeader1) || native == static_cast<std::int32_t>(kHeader2)) {
        h.swap = false;
        h.headerSize = static_cast<std::size_t>(native);
    } else if (swapped == static_cast<std::int32_t>(kHeader1) || swapped == static_cast<std::int32_t>(kHeader2)) {
        h.swap = true;
        h.headerSize = static_cast<std::size_t>(swapped);
    } else {
        return fail("not a NIfTI file (bad header size)");
    }
    h.v2 = h.headerSize == kHeader2;
    if (size < h.headerSize + 4)
        return fail("file is too short to be a NIfTI file");

    auto i16 = [&](std::size_t o) { return static_cast<int>(loadSwapped<std::int16_t>(d + o, h.swap)); };
    auto i32 = [&](std::size_t o) { return static_cast<int>(loadSwapped<std::int32_t>(d + o, h.swap)); };
    auto i64 = [&](std::size_t o) { return loadSwapped<std::int64_t>(d + o, h.swap); };
    auto f32 = [&](std::size_t o) { return static_cast<double>(loadSwapped<float>(d + o, h.swap)); };
    auto f64 = [&](std::size_t o) { return loadSwapped<double>(d + o, h.swap); };

    int datatype = 0;
    if (!h.v2) {
        if (std::memcmp(d + 344, "n+1\0", 4) != 0) {
            if (std::memcmp(d + 344, "ni1\0", 4) == 0)
                return fail("detached .hdr/.img pairs are not supported (use a single .nii file)");
            return fail("not a NIfTI-1 file (bad magic)");
        }
        for (std::size_t a = 0; a < 8; ++a) {
            h.dim[a] = i16(40 + 2 * a);
            h.pixdim[a] = f32(76 + 4 * a);
        }
        datatype = i16(70);
        h.voxOffset = static_cast<std::uint64_t>(std::max(0.0, f32(108)));
        h.slope = f32(112);
        h.intercept = f32(116);
        h.units = static_cast<unsigned char>(d[123]);
        h.qformCode = i16(252);
        h.sformCode = i16(254);
        for (std::size_t a = 0; a < 3; ++a) {
            h.quat[a] = f32(256 + 4 * a);
            h.qoffset[a] = f32(268 + 4 * a);
        }
        for (std::size_t r = 0; r < 3; ++r)
            for (std::size_t c = 0; c < 4; ++c)
                h.srow[r][c] = f32(280 + 16 * r + 4 * c);
    } else {
        if (std::memcmp(d + 4, "n+2\0", 4) != 0)
            return fail("not a NIfTI-2 file (bad magic)");
        datatype = i16(12);
        for (std::size_t a = 0; a < 8; ++a) {
            h.dim[a] = i64(16 + 8 * a);
            h.pixdim[a] = f64(104 + 8 * a);
        }
        const std::int64_t off = i64(168);
        h.voxOffset = off < 0 ? 0 : static_cast<std::uint64_t>(off);
        h.slope = f64(176);
        h.intercept = f64(184);
        h.qformCode = i32(344);
        h.sformCode = i32(348);
        for (std::size_t a = 0; a < 3; ++a) {
            h.quat[a] = f64(352 + 8 * a);
            h.qoffset[a] = f64(376 + 8 * a);
        }
        for (std::size_t r = 0; r < 3; ++r)
            for (std::size_t c = 0; c < 4; ++c)
                h.srow[r][c] = f64(400 + 32 * r + 8 * c);
        h.units = i32(500);
    }

    if (!parseDatatype(datatype, h.type))
        return fail("unsupported datatype " + std::to_string(datatype) +
                    " (complex, RGB and binary data are not supported)");
    if (h.dim[0] < 1 || h.dim[0] > 7)
        return fail("invalid number of dimensions: " + std::to_string(h.dim[0]));
    h.ndim = static_cast<int>(h.dim[0]);
    for (int a = 0; a < 3; ++a) {
        const std::int64_t n = a < h.ndim ? h.dim[static_cast<std::size_t>(a) + 1] : 1;
        if (n < 1 || n > 2147483647)
            return fail("invalid image size");
        h.dims[static_cast<std::size_t>(a)] = static_cast<int>(n);
    }
    // 4D and up: the first 3D volume. The remaining dimensions only have to be sane.
    for (int a = 3; a < h.ndim; ++a)
        if (h.dim[static_cast<std::size_t>(a) + 1] < 1)
            return fail("invalid image size");

    if (!(h.voxOffset >= h.headerSize + 4))
        h.voxOffset = h.headerSize + 4; // extensions start after the 4-byte extender; never before it
    if (!std::isfinite(h.slope) || h.slope == 0.0 || !std::isfinite(h.intercept)) {
        h.slope = 1.0;
        h.intercept = 0.0;
    }
    return h;
}

// ---------------------------------------------------------------------------------------------------------------
// geometry

double unitScaleToMm(int xyztUnits)
{
    switch (xyztUnits & 7) {
    case 1: return 1000.0; // metre
    case 3: return 0.001;  // micron
    default: return 1.0;   // millimetre or unknown
    }
}

Result<VolumeGeometry> buildGeometry(const Header& h, bool& flipX)
{
    const double mm = unitScaleToMm(h.units);
    Vec3 col[3], t;

    if (h.sformCode > 0) {
        for (std::size_t a = 0; a < 3; ++a)
            col[a] = Vec3{h.srow[0][a], h.srow[1][a], h.srow[2][a]} * mm;
        t = Vec3{h.srow[0][3], h.srow[1][3], h.srow[2][3]} * mm;
    } else if (h.qformCode > 0) {
        double b = h.quat[0], c = h.quat[1], d = h.quat[2];
        double a = 1.0 - (b * b + c * c + d * d);
        if (a < 1e-7) {
            const double n = std::sqrt(b * b + c * c + d * d);
            if (!(n > 0))
                return fail("invalid qform quaternion");
            b /= n;
            c /= n;
            d /= n;
            a = 0.0;
        } else {
            a = std::sqrt(a);
        }
        const double R[3][3] = {{a * a + b * b - c * c - d * d, 2 * (b * c - a * d), 2 * (b * d + a * c)},
                                {2 * (b * c + a * d), a * a + c * c - b * b - d * d, 2 * (c * d - a * b)},
                                {2 * (b * d - a * c), 2 * (c * d + a * b), a * a + d * d - c * c - b * b}};
        const double qfac = h.pixdim[0] < 0 ? -1.0 : 1.0;
        const double s[3] = {std::abs(h.pixdim[1]), std::abs(h.pixdim[2]), std::abs(h.pixdim[3]) * qfac};
        for (std::size_t k = 0; k < 3; ++k)
            col[k] = Vec3{R[0][k], R[1][k], R[2][k]} * (s[k] * mm);
        t = Vec3{h.qoffset[0], h.qoffset[1], h.qoffset[2]} * mm;
    } else {
        for (std::size_t k = 0; k < 3; ++k) {
            const double s = h.pixdim[k + 1] != 0 ? std::abs(h.pixdim[k + 1]) : 1.0;
            Vec3 c;
            (k == 0 ? c.x : k == 1 ? c.y : c.z) = s * mm;
            col[k] = c;
        }
    }

    for (const Vec3& c : col)
        if (!(length(c) > 0) || !std::isfinite(length(c)))
            return fail("the affine transform has a zero-length or invalid axis");

    constexpr double kShear = 1e-3;
    const Vec3 n0 = normalized(col[0]);
    const Vec3 u1 = col[1] - n0 * dot(col[1], n0);
    if (!(length(u1) > 0) || std::abs(dot(normalized(col[1]), n0)) > kShear)
        return fail("the affine transform is sheared (axes are not orthogonal)");
    const Vec3 n1 = normalized(u1);
    Vec3 normal = cross(n0, n1);
    if (std::abs(dot(normal, normalized(col[2]))) < 1.0 - kShear)
        return fail("the affine transform is sheared (axes are not orthogonal)");

    VolumeGeometry g;
    g.dims = h.dims;
    g.frame = PatientFrame::RAS;
    g.spacing = {length(col[0]), length(col[1]), length(col[2])};
    g.origin = t;
    Vec3 d0 = n0;
    flipX = dot(normal, col[2]) < 0.0;
    if (flipX) {
        // left-handed storage: walk the first axis backwards so the frame is right-handed
        d0 = -n0;
        g.origin = t + col[0] * static_cast<double>(h.dims[0] - 1);
        normal = cross(d0, n1);
    }
    g.direction = {d0, n1, normal};
    if (auto valid = g.validate(); !valid)
        return fail("invalid geometry: " + valid.error().message);
    return g;
}

// ---------------------------------------------------------------------------------------------------------------
// voxels

struct Converted {
    VoxelType type;
    std::vector<std::byte> bytes;
};

template<class D, class S>
void copyConverted(const std::uint8_t* src, bool swap, const std::array<int, 3>& dims, bool flipX, D* dst)
{
    const std::size_t nx = static_cast<std::size_t>(dims[0]);
    const std::size_t rows = static_cast<std::size_t>(dims[1]) * static_cast<std::size_t>(dims[2]);
    for (std::size_t r = 0; r < rows; ++r) {
        const std::uint8_t* in = src + r * nx * sizeof(S);
        D* out = dst + r * nx;
        for (std::size_t i = 0; i < nx; ++i) {
            const std::size_t si = flipX ? nx - 1 - i : i;
            out[i] = static_cast<D>(loadSwapped<S>(in + si * sizeof(S), swap));
        }
    }
}

template<class D, class S>
Converted emit(const std::uint8_t* src, bool swap, const Header& h, bool flipX, VoxelType type)
{
    std::vector<D> out(static_cast<std::size_t>(h.voxelCount()));
    copyConverted<D, S>(src, swap, h.dims, flipX, out.data());
    std::vector<std::byte> bytes(out.size() * sizeof(D));
    std::memcpy(bytes.data(), out.data(), bytes.size());
    return {type, std::move(bytes)};
}

template<class S>
Converted convertFrom(const std::uint8_t* src, const Header& h, bool flipX)
{
    constexpr bool native = std::is_same_v<S, std::uint8_t> || std::is_same_v<S, std::int16_t> ||
                            std::is_same_v<S, std::uint16_t> || std::is_same_v<S, float>;
    if constexpr (native) {
        return emit<S, S>(src, h.swap, h, flipX, VoxelTypeOf<S>::value);
    } else {
        const std::size_t count = static_cast<std::size_t>(h.voxelCount());
        double lo = 1e300, hi = -1e300;
        bool integral = true;
        for (std::size_t i = 0; i < count; ++i) {
            const double v = static_cast<double>(loadSwapped<S>(src + i * sizeof(S), h.swap));
            lo = std::min(lo, v);
            hi = std::max(hi, v);
            if (integral && v != std::floor(v))
                integral = false;
        }
        if (count > 0 && integral && lo >= -32768.0 && hi <= 32767.0)
            return emit<std::int16_t, S>(src, h.swap, h, flipX, VoxelType::Int16);
        if (count > 0 && integral && lo >= 0.0 && hi <= 65535.0)
            return emit<std::uint16_t, S>(src, h.swap, h, flipX, VoxelType::UInt16);
        return emit<float, S>(src, h.swap, h, flipX, VoxelType::Float32);
    }
}

Converted convertVoxels(const std::uint8_t* src, const Header& h, bool flipX)
{
    switch (h.type) {
    case Dt::U8: return convertFrom<std::uint8_t>(src, h, flipX);
    case Dt::I8: return convertFrom<std::int8_t>(src, h, flipX);
    case Dt::I16: return convertFrom<std::int16_t>(src, h, flipX);
    case Dt::U16: return convertFrom<std::uint16_t>(src, h, flipX);
    case Dt::I32: return convertFrom<std::int32_t>(src, h, flipX);
    case Dt::U32: return convertFrom<std::uint32_t>(src, h, flipX);
    case Dt::I64: return convertFrom<std::int64_t>(src, h, flipX);
    case Dt::U64: return convertFrom<std::uint64_t>(src, h, flipX);
    case Dt::F32: return convertFrom<float>(src, h, flipX);
    case Dt::F64: return convertFrom<double>(src, h, flipX);
    }
    return {VoxelType::UInt8, {}};
}

// ---------------------------------------------------------------------------------------------------------------

/// Decompresses a gzip file. The header is parsed as soon as it is available so that a stream that is far
/// longer than the header announces (a corrupt file or a decompression bomb) stops early.
Result<Bytes> gunzipFile(std::span<const std::uint8_t> file)
{
    MVX_PROFILE_ZONE("volume.gunzip");
    Bytes out;
    std::uint64_t cap = 0;
    std::string problem;
    const std::string err = detail::gunzip(file.data(), file.size(), [&](const std::uint8_t* p, std::size_t n) {
        out.insert(out.end(), p, p + n);
        if (cap == 0 && out.size() >= kHeader2 + 4) {
            auto h = parseHeader(out.data(), out.size());
            if (!h) {
                problem = h.error().message;
                return false;
            }
            cap = h.value().dataEnd();
        }
        if (cap != 0 && out.size() > cap + (1u << 20)) {
            problem = "NIfTI: compressed data is longer than the header announces";
            return false;
        }
        return true;
    });
    if (!problem.empty())
        return makeError(ErrorCode::InvalidArgument, problem);
    if (!err.empty())
        return fail(err);
    return out;
}

Result<std::shared_ptr<const ImageVolume>> decode(std::span<const std::uint8_t> file)
{
    Bytes unpacked;
    if (file.size() >= 2 && file[0] == 0x1f && file[1] == 0x8b) {
        auto r = gunzipFile(file);
        if (!r)
            return r.error();
        unpacked = std::move(r).value();
        file = unpacked;
    }

    auto parsed = parseHeader(file.data(), file.size());
    if (!parsed)
        return parsed.error();
    const Header& h = parsed.value();
    if (h.voxelCount() > (1ull << 32))
        return fail("volume has too many voxels");
    if (h.dataEnd() > file.size())
        return fail("data is shorter than the header announces");

    bool flipX = false;
    auto geometry = buildGeometry(h, flipX);
    if (!geometry)
        return geometry.error();

    MVX_PROFILE_ZONE("volume.finish");
    Converted c = convertVoxels(file.data() + h.voxOffset, h, flipX);
    return ImageVolume::createRaw(geometry.value(), c.type, std::move(c.bytes), h.slope, h.intercept);
}

} // namespace

Result<std::shared_ptr<const ImageVolume>> readNifti(std::span<const std::byte> file)
{
    return decode(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(file.data()), file.size()));
}

Result<std::shared_ptr<const ImageVolume>> loadNifti(const std::string& utf8Path)
{
    MVX_PROFILE_ZONE("volume.loadNifti");
    Bytes bytes;
    bool whole = false;
    {
        MVX_PROFILE_ZONE("volume.readFile");
        if (!detail::readFilePrefix(detail::pathFromUtf8(utf8Path), static_cast<std::size_t>(-1), bytes, whole))
            return makeError(ErrorCode::InvalidArgument, "NIfTI: cannot read " + utf8Path);
    }
    return decode(bytes);
}

} // namespace mvx
