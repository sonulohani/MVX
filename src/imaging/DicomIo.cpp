// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/imaging/DicomIo.hpp>
#include <mvx/core/Profiler.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <numeric>
#include <optional>
#include <string_view>

#include "FileUtil.hpp"

namespace mvx {

namespace {

using Bytes = std::vector<std::uint8_t>;
namespace fs = std::filesystem;

Error fail(const std::string& what)
{
    return makeError(ErrorCode::InvalidArgument, "DICOM: " + what);
}

constexpr std::uint32_t kUndefinedLength = 0xFFFFFFFFu;

// Tags this reader looks at: (group << 16) | element.
constexpr std::uint32_t kModality = 0x00080060, kSeriesDescription = 0x0008103E, kSliceThickness = 0x00180050,
                        kSpacingBetweenSlices = 0x00180088, kStudyUid = 0x0020000D, kSeriesUid = 0x0020000E,
                        kSeriesNumber = 0x00200011, kInstanceNumber = 0x00200013, kImagePosition = 0x00200032,
                        kImageOrientation = 0x00200037, kSamplesPerPixel = 0x00280002,
                        kPhotometric = 0x00280004, kNumberOfFrames = 0x00280008, kRows = 0x00280010,
                        kColumns = 0x00280011, kPixelSpacing = 0x00280030, kBitsAllocated = 0x00280100,
                        kBitsStored = 0x00280101, kPixelRepresentation = 0x00280103,
                        kRescaleIntercept = 0x00281052, kRescaleSlope = 0x00281053,
                        kFloatPixelData = 0x7FE00008, kDoublePixelData = 0x7FE00009, kPixelData = 0x7FE00010;

constexpr const char* kImplicitLE = "1.2.840.10008.1.2";
constexpr const char* kExplicitLE = "1.2.840.10008.1.2.1";
constexpr const char* kExplicitBE = "1.2.840.10008.1.2.2";
constexpr const char* kDeflated = "1.2.840.10008.1.2.1.99";

/// What the reader needs from one file.
struct Slice {
    fs::path path;
    std::string seriesUid, studyUid, modality, description, photometric;
    std::string unsupported; ///< non-empty: this file cannot be decoded, and why
    int seriesNumber = 0, instanceNumber = 0;
    bool hasPosition = false, hasOrientation = false;
    Vec3 position;
    std::array<double, 6> orientation{1, 0, 0, 0, 1, 0};
    double pixelSpacing[2]{1.0, 1.0}; ///< row spacing (between rows), column spacing
    bool hasPixelSpacing = false;
    double sliceThickness = 0.0, spacingBetween = 0.0;
    int samples = 1, rows = 0, columns = 0, bitsAllocated = 0, bitsStored = 0, pixelRepresentation = 0, frames = 1;
    double slope = 1.0, intercept = 0.0;
    bool bigEndian = false;
    std::uint64_t pixelOffset = 0, pixelLength = 0;
};

enum class Status { Ok, NotDicom, NotImage, Truncated, Invalid, Unsupported };

struct Parsed {
    Status status = Status::Ok;
    std::string message;
    Slice slice;
};

// ---------------------------------------------------------------------------------------------------------------
// parser

struct ElementHeader {
    std::uint32_t tag = 0;
    char vr[2]{0, 0};
    std::uint32_t length = 0;
    std::size_t headerSize = 0;
};

class Parser {
public:
    Parser(const std::uint8_t* data, std::size_t size) : m_d(data), m_n(size) {}

    Parsed run()
    {
        Parsed out;
        if (m_n < 132 || std::memcmp(m_d + 128, "DICM", 4) != 0)
            return status(Status::NotDicom, "no DICOM preamble");

        std::size_t pos = 132;
        std::string transferSyntax = kImplicitLE;
        // file meta information: group 0002, always explicit VR little endian
        while (need(pos, 8) && u16(pos, false) == 0x0002) {
            ElementHeader e;
            if (!header(pos, true, false, e))
                return status(Status::Truncated, "truncated meta information");
            if (e.length == kUndefinedLength)
                return status(Status::Invalid, "undefined length in the file meta information");
            const std::size_t value = pos + e.headerSize;
            if (!need(value, e.length))
                return status(Status::Truncated, "truncated meta information");
            if (e.tag == 0x00020010)
                transferSyntax = text(value, e.length);
            pos = value + e.length;
        }

        const bool explicitVr = transferSyntax != kImplicitLE;
        const bool bigEndian = transferSyntax == kExplicitBE;
        if (transferSyntax == kDeflated)
            return status(Status::Unsupported, "the deflated transfer syntax (" + transferSyntax + ") is not supported");
        // other syntaxes are explicit VR little endian with encapsulated (compressed) pixel data: the header is
        // readable, the pixels are not. The slice records why so the series can be listed and the error is clear.

        Slice& s = out.slice;
        s.bigEndian = bigEndian;
        if (transferSyntax != kImplicitLE && transferSyntax != kExplicitLE && transferSyntax != kExplicitBE)
            s.unsupported = "compressed transfer syntax " + transferSyntax +
                            " is not supported (only uncompressed images can be loaded)";

        while (true) {
            ElementHeader e;
            if (!header(pos, explicitVr, bigEndian, e))
                return status(Status::Truncated, "no pixel data before the end of the data");
            if (e.tag >> 16 == 0xFFFE)
                return status(Status::Invalid, "unexpected item tag at the top level");

            if (e.tag == kPixelData) {
                s.pixelOffset = pos + e.headerSize;
                if (e.length == kUndefinedLength) {
                    if (s.unsupported.empty())
                        s.unsupported = "encapsulated pixel data is not supported";
                    s.pixelLength = 0;
                } else {
                    s.pixelLength = e.length;
                }
                out.status = Status::Ok;
                return out;
            }
            if (e.tag == kFloatPixelData || e.tag == kDoublePixelData)
                s.unsupported = "floating-point pixel data is not supported";

            if (e.length == kUndefinedLength) {
                // a sequence (or an element of unknown VR) with undefined length: skip its items
                const bool nestedExplicit = explicitVr && !(e.vr[0] == 'U' && e.vr[1] == 'N');
                pos += e.headerSize;
                const Status st = skipItems(pos, nestedExplicit, bigEndian, 0);
                if (st != Status::Ok)
                    return status(st, st == Status::Truncated ? "truncated sequence" : "malformed sequence");
                continue;
            }

            const std::size_t value = pos + e.headerSize;
            if (!need(value, e.length))
                return status(Status::Truncated, "truncated element");
            readValue(s, e.tag, value, e.length, bigEndian);
            pos = value + e.length;
        }
    }

private:
    Parsed status(Status st, std::string message) const
    {
        Parsed p;
        p.status = st;
        p.message = std::move(message);
        return p;
    }

    bool need(std::size_t pos, std::size_t n) const { return pos <= m_n && n <= m_n - pos; }

    std::uint16_t u16(std::size_t pos, bool be) const
    {
        return be ? static_cast<std::uint16_t>((m_d[pos] << 8) | m_d[pos + 1])
                  : static_cast<std::uint16_t>(m_d[pos] | (m_d[pos + 1] << 8));
    }
    std::uint32_t u32(std::size_t pos, bool be) const
    {
        return be ? (std::uint32_t(m_d[pos]) << 24) | (std::uint32_t(m_d[pos + 1]) << 16) |
                        (std::uint32_t(m_d[pos + 2]) << 8) | std::uint32_t(m_d[pos + 3])
                  : std::uint32_t(m_d[pos]) | (std::uint32_t(m_d[pos + 1]) << 8) |
                        (std::uint32_t(m_d[pos + 2]) << 16) | (std::uint32_t(m_d[pos + 3]) << 24);
    }

    static bool isLongVr(const char vr[2])
    {
        static constexpr const char* kLong[] = {"OB", "OD", "OF", "OL", "OV", "OW", "SQ", "SV", "UC", "UN", "UR", "UT", "UV"};
        for (const char* l : kLong)
            if (l[0] == vr[0] && l[1] == vr[1])
                return true;
        return false;
    }

    /// Reads the element header at `pos`. Item and delimitation tags (group FFFE) never carry a VR.
    bool header(std::size_t pos, bool explicitVr, bool be, ElementHeader& e) const
    {
        if (!need(pos, 8))
            return false;
        e.tag = (std::uint32_t(u16(pos, be)) << 16) | u16(pos + 2, be);
        if (!explicitVr || (e.tag >> 16) == 0xFFFE) {
            e.vr[0] = e.vr[1] = 0;
            e.length = u32(pos + 4, be);
            e.headerSize = 8;
            return true;
        }
        e.vr[0] = static_cast<char>(m_d[pos + 4]);
        e.vr[1] = static_cast<char>(m_d[pos + 5]);
        if (isLongVr(e.vr)) {
            if (!need(pos, 12))
                return false;
            e.length = u32(pos + 8, be);
            e.headerSize = 12;
        } else {
            e.length = u16(pos + 6, be);
            e.headerSize = 8;
        }
        return true;
    }

    /// `pos` is just after an undefined-length element's header; moves it past the sequence delimiter.
    Status skipItems(std::size_t& pos, bool explicitVr, bool be, int depth) const
    {
        if (depth > 32)
            return Status::Invalid;
        while (true) {
            ElementHeader item;
            if (!header(pos, false, be, item))
                return Status::Truncated;
            pos += 8;
            if (item.tag == 0xFFFEE0DD)
                return Status::Ok;
            if (item.tag != 0xFFFEE000)
                return Status::Invalid;
            if (item.length != kUndefinedLength) {
                if (!need(pos, item.length))
                    return Status::Truncated;
                pos += item.length;
                continue;
            }
            while (true) { // elements up to the item delimiter
                ElementHeader e;
                if (!header(pos, explicitVr, be, e))
                    return Status::Truncated;
                if (e.tag == 0xFFFEE00D) {
                    pos += 8;
                    break;
                }
                pos += e.headerSize;
                if (e.length == kUndefinedLength) {
                    const bool nested = explicitVr && !(e.vr[0] == 'U' && e.vr[1] == 'N');
                    const Status st = skipItems(pos, nested, be, depth + 1);
                    if (st != Status::Ok)
                        return st;
                } else {
                    if (!need(pos, e.length))
                        return Status::Truncated;
                    pos += e.length;
                }
            }
        }
    }

    std::string text(std::size_t pos, std::size_t len) const
    {
        std::string s(reinterpret_cast<const char*>(m_d + pos), len);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\0'))
            s.pop_back();
        std::size_t b = 0;
        while (b < s.size() && s[b] == ' ')
            ++b;
        return s.substr(b);
    }

    std::vector<double> decimals(std::size_t pos, std::size_t len) const
    {
        std::vector<double> out;
        const std::string s = text(pos, len);
        std::size_t at = 0;
        while (at <= s.size()) {
            std::size_t end = s.find('\\', at);
            if (end == std::string::npos)
                end = s.size();
            const std::string part = s.substr(at, end - at);
            char* stop = nullptr;
            const double v = std::strtod(part.c_str(), &stop);
            out.push_back(stop == part.c_str() ? std::nan("") : v);
            at = end + 1;
        }
        return out;
    }

    int integer(std::size_t pos, std::size_t len) const { return std::atoi(text(pos, len).c_str()); }
    int unsignedShort(std::size_t pos, std::size_t len, bool be) const { return len >= 2 ? u16(pos, be) : 0; }

    void readValue(Slice& s, std::uint32_t tag, std::size_t pos, std::size_t len, bool be) const
    {
        switch (tag) {
        case kModality: s.modality = text(pos, len); break;
        case kSeriesDescription: s.description = text(pos, len); break;
        case kStudyUid: s.studyUid = text(pos, len); break;
        case kSeriesUid: s.seriesUid = text(pos, len); break;
        case kSeriesNumber: s.seriesNumber = integer(pos, len); break;
        case kInstanceNumber: s.instanceNumber = integer(pos, len); break;
        case kSliceThickness: {
            const auto v = decimals(pos, len);
            if (!v.empty() && std::isfinite(v[0]))
                s.sliceThickness = v[0];
            break;
        }
        case kSpacingBetweenSlices: {
            const auto v = decimals(pos, len);
            if (!v.empty() && std::isfinite(v[0]))
                s.spacingBetween = v[0];
            break;
        }
        case kImagePosition: {
            const auto v = decimals(pos, len);
            if (v.size() == 3 && std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2])) {
                s.position = {v[0], v[1], v[2]};
                s.hasPosition = true;
            }
            break;
        }
        case kImageOrientation: {
            const auto v = decimals(pos, len);
            if (v.size() == 6 && std::all_of(v.begin(), v.end(), [](double d) { return std::isfinite(d); })) {
                std::copy(v.begin(), v.end(), s.orientation.begin());
                s.hasOrientation = true;
            }
            break;
        }
        case kPixelSpacing: {
            const auto v = decimals(pos, len);
            if (v.size() == 2 && v[0] > 0 && v[1] > 0 && std::isfinite(v[0]) && std::isfinite(v[1])) {
                s.pixelSpacing[0] = v[0];
                s.pixelSpacing[1] = v[1];
                s.hasPixelSpacing = true;
            }
            break;
        }
        case kSamplesPerPixel: s.samples = unsignedShort(pos, len, be); break;
        case kPhotometric: s.photometric = text(pos, len); break;
        case kNumberOfFrames: s.frames = std::max(1, integer(pos, len)); break;
        case kRows: s.rows = unsignedShort(pos, len, be); break;
        case kColumns: s.columns = unsignedShort(pos, len, be); break;
        case kBitsAllocated: s.bitsAllocated = unsignedShort(pos, len, be); break;
        case kBitsStored: s.bitsStored = unsignedShort(pos, len, be); break;
        case kPixelRepresentation: s.pixelRepresentation = unsignedShort(pos, len, be); break;
        case kRescaleIntercept: {
            const auto v = decimals(pos, len);
            if (!v.empty() && std::isfinite(v[0]))
                s.intercept = v[0];
            break;
        }
        case kRescaleSlope: {
            const auto v = decimals(pos, len);
            if (!v.empty() && std::isfinite(v[0]) && v[0] != 0.0)
                s.slope = v[0];
            break;
        }
        default: break;
        }
    }

    const std::uint8_t* m_d;
    std::size_t m_n;
};

/// Parses the header of one file, reading as little of it as possible: the prefix grows until the pixel data
/// element is reached.
Parsed parseFile(const fs::path& path)
{
    Parsed result;
    Bytes buffer;
    for (std::size_t limit = 256u << 10;; limit *= 8) {
        bool whole = false;
        if (!detail::readFilePrefix(path, limit, buffer, whole)) {
            result.status = Status::Invalid;
            result.message = "cannot read the file";
            return result;
        }
        result = Parser(buffer.data(), buffer.size()).run();
        if (result.status == Status::Truncated) {
            if (!whole)
                continue; // the header is longer than what was read
            result.status = Status::NotImage; // no pixel data element: not an image
            result.message = "no pixel data";
        }
        break;
    }
    result.slice.path = path;
    return result;
}

// ---------------------------------------------------------------------------------------------------------------
// series

struct Scan {
    std::map<std::string, std::vector<Slice>> series; ///< by series instance UID
    std::string firstProblem;                          ///< first file that is DICOM but unreadable
};

/// `strict`: every path must be a DICOM image (explicit file lists); otherwise other files are skipped.
Scan scanFiles(const std::vector<fs::path>& files, bool strict)
{
    MVX_PROFILE_ZONE("volume.dicom.scan");
    Scan scan;
    for (const fs::path& f : files) {
        Parsed p = parseFile(f);
        switch (p.status) {
        case Status::Ok: scan.series[p.slice.seriesUid].push_back(std::move(p.slice)); break;
        case Status::NotDicom:
        case Status::NotImage:
            if (strict && scan.firstProblem.empty())
                scan.firstProblem = detail::pathToUtf8(f) + ": not a DICOM image (" + p.message + ")";
            break;
        case Status::Truncated:
        case Status::Invalid:
        case Status::Unsupported:
            if (scan.firstProblem.empty())
                scan.firstProblem = detail::pathToUtf8(f) + ": " + p.message;
            break;
        }
    }
    return scan;
}

Result<std::vector<fs::path>> listFiles(const std::string& utf8Directory, bool recursive)
{
    std::error_code ec;
    const fs::path dir = detail::pathFromUtf8(utf8Directory);
    if (!fs::is_directory(dir, ec))
        return fail("not a directory: " + utf8Directory);
    std::vector<fs::path> files;
    if (recursive) {
        for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec))
                files.push_back(it->path());
    } else {
        for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec))
                files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

DicomSeriesInfo infoOf(const std::vector<Slice>& slices)
{
    const Slice& first = *std::min_element(slices.begin(), slices.end(), [](const Slice& a, const Slice& b) {
        return a.instanceNumber < b.instanceNumber;
    });
    DicomSeriesInfo i;
    i.seriesInstanceUid = first.seriesUid;
    i.studyInstanceUid = first.studyUid;
    i.modality = first.modality;
    i.seriesDescription = first.description;
    i.seriesNumber = first.seriesNumber;
    i.imageCount = static_cast<int>(slices.size());
    i.rows = first.rows;
    i.columns = first.columns;
    return i;
}

bool close(double a, double b, double tol) { return std::abs(a - b) <= tol; }

template<class D>
void storeSlice(D* dst, const std::int32_t* values, std::size_t n)
{
    for (std::size_t i = 0; i < n; ++i)
        dst[i] = static_cast<D>(values[i]);
}

Result<DicomSeries> assemble(std::vector<Slice> slices)
{
    MVX_PROFILE_ZONE("volume.dicom.assemble");
    const Slice& ref = slices.front();
    const std::size_t count = slices.size();

    // --- what can be decoded at all, and does every slice agree
    for (const Slice& s : slices)
        if (!s.unsupported.empty())
            return fail(detail::pathToUtf8(s.path) + ": " + s.unsupported);
    for (const Slice& s : slices) {
        const std::string where = detail::pathToUtf8(s.path) + ": ";
        if (s.frames > 1)
            return fail(where + "multi-frame images are not supported");
        if (s.samples != 1)
            return fail(where + "only single-channel (grayscale) images are supported");
        if (s.photometric != "MONOCHROME2")
            return fail(where + "unsupported photometric interpretation '" + s.photometric +
                        "' (only MONOCHROME2 is supported)");
        if (s.bitsAllocated != 8 && s.bitsAllocated != 16)
            return fail(where + "unsupported BitsAllocated " + std::to_string(s.bitsAllocated) +
                        " (8 and 16 are supported)");
        if (s.bitsStored < 1 || s.bitsStored > s.bitsAllocated)
            return fail(where + "invalid BitsStored");
        if (s.rows <= 0 || s.columns <= 0)
            return fail(where + "missing or invalid image size");
        if (s.pixelRepresentation != 0 && s.pixelRepresentation != 1)
            return fail(where + "invalid PixelRepresentation");
        if (s.rows != ref.rows || s.columns != ref.columns)
            return fail(where + "the slices of the series have different sizes");
        if (s.bitsAllocated != ref.bitsAllocated || s.bitsStored != ref.bitsStored ||
            s.pixelRepresentation != ref.pixelRepresentation || s.bigEndian != ref.bigEndian)
            return fail(where + "the slices of the series have different pixel formats");
        if (!close(s.pixelSpacing[0], ref.pixelSpacing[0], 1e-3 * ref.pixelSpacing[0]) ||
            !close(s.pixelSpacing[1], ref.pixelSpacing[1], 1e-3 * ref.pixelSpacing[1]))
            return fail(where + "the slices of the series have different pixel spacing");
        for (std::size_t a = 0; a < 6; ++a)
            if (!close(s.orientation[a], ref.orientation[a], 1e-4))
                return fail(where + "the slices of the series have different orientations");
        if (count > 1 && !s.hasPosition)
            return fail(where + "the slice has no Image Position (Patient)");
    }
    if (std::uint64_t(ref.rows) * ref.columns * count > (1ull << 32))
        return fail("volume has too many voxels");

    // --- orientation: orthonormalise the row and column cosines (they are stored with limited precision)
    Vec3 row{ref.orientation[0], ref.orientation[1], ref.orientation[2]};
    Vec3 col{ref.orientation[3], ref.orientation[4], ref.orientation[5]};
    if (std::abs(length(row) - 1.0) > 1e-2 || std::abs(length(col) - 1.0) > 1e-2 ||
        std::abs(dot(normalized(row), normalized(col))) > 1e-3)
        return fail("invalid Image Orientation (Patient)");
    row = normalized(row);
    col = normalized(col - row * dot(col, row));
    const Vec3 normal = cross(row, col);

    // --- order the slices along the normal and check the grid is regular
    std::vector<double> along(count);
    for (std::size_t i = 0; i < count; ++i)
        along[i] = dot(slices[i].position, normal);
    std::vector<std::size_t> order(count);
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        if (along[a] != along[b])
            return along[a] < along[b];
        return slices[a].instanceNumber < slices[b].instanceNumber;
    });

    double dz = 1.0;
    if (count > 1) {
        const double mean = (along[order.back()] - along[order.front()]) / static_cast<double>(count - 1);
        double lo = 1e300, hi = -1e300;
        for (std::size_t i = 1; i < count; ++i) {
            const double d = along[order[i]] - along[order[i - 1]];
            lo = std::min(lo, d);
            hi = std::max(hi, d);
        }
        if (lo < 1e-3)
            return fail("two slices share the same position (the series holds several acquisitions or phases)");
        if (hi - lo > std::max(0.01 * mean, 1e-3))
            return fail("the slice spacing is not uniform (" + std::to_string(lo) + " to " + std::to_string(hi) +
                        " mm)");
        dz = mean;
        // gantry tilt shears the grid: the slices drift sideways as they advance
        const Vec3 p0 = slices[order.front()].position;
        const double tolerance = 0.1 * std::min(ref.pixelSpacing[0], ref.pixelSpacing[1]) + 1e-3;
        for (std::size_t i = 1; i < count; ++i) {
            const Vec3 d = slices[order[i]].position - p0;
            if (length(d - normal * dot(d, normal)) > tolerance)
                return fail("the slices are not stacked along their normal (gantry tilt is not supported)");
        }
    } else if (ref.spacingBetween > 0.0) {
        dz = ref.spacingBetween;
    } else if (ref.sliceThickness > 0.0) {
        dz = ref.sliceThickness;
    }

    VolumeGeometry g;
    g.dims = {ref.columns, ref.rows, static_cast<int>(count)};
    g.frame = PatientFrame::LPS;
    g.origin = ref.hasPosition ? slices[order.front()].position : Vec3{};
    g.spacing = {ref.pixelSpacing[1], ref.pixelSpacing[0], dz};
    g.direction = {row, col, normal};
    if (auto valid = g.validate(); !valid)
        return fail("invalid geometry: " + valid.error().message);

    // --- rescale and the voxel type
    bool uniformRescale = true;
    for (const Slice& s : slices)
        if (!close(s.slope, ref.slope, 1e-9 * std::abs(ref.slope)) || !close(s.intercept, ref.intercept, 1e-9))
            uniformRescale = false;

    VoxelType type = VoxelType::Float32;
    if (uniformRescale) {
        if (ref.bitsAllocated == 8 && ref.pixelRepresentation == 0)
            type = VoxelType::UInt8;
        else if (ref.pixelRepresentation == 1 || ref.bitsAllocated == 8)
            type = VoxelType::Int16; // signed values (8-bit ones are widened)
        else
            type = VoxelType::UInt16;
    }

    // --- pixels
    const std::size_t pixels = static_cast<std::size_t>(ref.rows) * static_cast<std::size_t>(ref.columns);
    const std::size_t bytesPerPixel = static_cast<std::size_t>(ref.bitsAllocated / 8);
    const std::size_t sliceBytes = pixels * bytesPerPixel;
    std::vector<std::byte> voxels(static_cast<std::size_t>(g.voxelCount()) * bytesPerVoxel(type));
    Bytes raw(sliceBytes);
    std::vector<std::int32_t> values(pixels);

    MVX_PROFILE_ZONE("volume.dicom.pixels");
    for (std::size_t k = 0; k < count; ++k) {
        const Slice& s = slices[order[k]];
        if (s.pixelLength < sliceBytes)
            return fail(detail::pathToUtf8(s.path) + ": the pixel data is shorter than the image size");
        if (!detail::readFileRange(s.path, s.pixelOffset, sliceBytes, raw.data()))
            return fail(detail::pathToUtf8(s.path) + ": cannot read the pixel data");

        if (bytesPerPixel == 1) {
            for (std::size_t i = 0; i < pixels; ++i)
                values[i] = s.pixelRepresentation == 1 ? static_cast<std::int8_t>(raw[i]) : raw[i];
        } else {
            const int shift = 16 - s.bitsStored;
            for (std::size_t i = 0; i < pixels; ++i) {
                std::uint16_t v = s.bigEndian ? static_cast<std::uint16_t>((raw[2 * i] << 8) | raw[2 * i + 1])
                                              : static_cast<std::uint16_t>(raw[2 * i] | (raw[2 * i + 1] << 8));
                if (s.pixelRepresentation == 1) {
                    // sign-extend from BitsStored
                    values[i] = static_cast<std::int16_t>(static_cast<std::uint16_t>(v << shift)) >> shift;
                } else {
                    values[i] = shift > 0 ? (v & static_cast<std::uint16_t>(0xFFFFu >> shift)) : v;
                }
            }
        }

        std::byte* dst = voxels.data() + k * pixels * bytesPerVoxel(type);
        switch (type) {
        case VoxelType::UInt8: storeSlice(reinterpret_cast<std::uint8_t*>(dst), values.data(), pixels); break;
        case VoxelType::Int16: storeSlice(reinterpret_cast<std::int16_t*>(dst), values.data(), pixels); break;
        case VoxelType::UInt16: storeSlice(reinterpret_cast<std::uint16_t*>(dst), values.data(), pixels); break;
        case VoxelType::Float32: {
            auto* out = reinterpret_cast<float*>(dst);
            for (std::size_t i = 0; i < pixels; ++i)
                out[i] = static_cast<float>(values[i] * s.slope + s.intercept);
            break;
        }
        }
    }

    auto volume = ImageVolume::createRaw(g, type, std::move(voxels), uniformRescale ? ref.slope : 1.0,
                                         uniformRescale ? ref.intercept : 0.0);
    if (!volume)
        return volume.error();
    DicomSeries out;
    out.volume = std::move(volume).value();
    out.info = infoOf(slices);
    return out;
}

Result<DicomSeries> loadFrom(const std::vector<fs::path>& files, bool strict, const DicomLoadOptions& options,
                             const std::string& what)
{
    Scan scan = scanFiles(files, strict);
    if (strict && !scan.firstProblem.empty())
        return fail(scan.firstProblem);
    if (scan.series.empty())
        return fail(scan.firstProblem.empty() ? "no DICOM images found in " + what : scan.firstProblem);

    std::vector<Slice>* chosen = nullptr;
    if (!options.seriesInstanceUid.empty()) {
        const auto it = scan.series.find(options.seriesInstanceUid);
        if (it == scan.series.end())
            return fail("series " + options.seriesInstanceUid + " not found in " + what);
        chosen = &it->second;
    } else if (scan.series.size() == 1) {
        chosen = &scan.series.begin()->second;
    } else {
        return fail(std::to_string(scan.series.size()) + " series found in " + what +
                    ": choose one with DicomLoadOptions::seriesInstanceUid (see listDicomSeries)");
    }
    return assemble(std::move(*chosen));
}

} // namespace

Result<std::vector<DicomSeriesInfo>> listDicomSeries(const std::string& utf8Directory, bool recursive)
{
    MVX_PROFILE_ZONE("volume.dicom.list");
    auto files = listFiles(utf8Directory, recursive);
    if (!files)
        return files.error();
    const Scan scan = scanFiles(files.value(), false);
    std::vector<DicomSeriesInfo> out;
    for (const auto& [uid, slices] : scan.series)
        out.push_back(infoOf(slices));
    std::sort(out.begin(), out.end(), [](const DicomSeriesInfo& a, const DicomSeriesInfo& b) {
        return a.seriesNumber != b.seriesNumber ? a.seriesNumber < b.seriesNumber
                                                : a.seriesInstanceUid < b.seriesInstanceUid;
    });
    return out;
}

Result<DicomSeries> loadDicomSeries(const std::string& utf8Directory, const DicomLoadOptions& options)
{
    MVX_PROFILE_ZONE("volume.loadDicomSeries");
    auto files = listFiles(utf8Directory, options.recursive);
    if (!files)
        return files.error();
    return loadFrom(files.value(), false, options, utf8Directory);
}

Result<DicomSeries> loadDicomFiles(std::span<const std::string> utf8Paths, const DicomLoadOptions& options)
{
    MVX_PROFILE_ZONE("volume.loadDicomFiles");
    if (utf8Paths.empty())
        return fail("no files given");
    std::vector<fs::path> files;
    files.reserve(utf8Paths.size());
    for (const std::string& p : utf8Paths)
        files.push_back(detail::pathFromUtf8(p));
    return loadFrom(files, true, options, "the given files");
}

} // namespace mvx
