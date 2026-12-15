// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/imaging/NrrdIo.hpp>
#include <mvx/core/Profiler.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string_view>
#include <vector>

#include "Inflate.hpp"

namespace mvx {

namespace {

using Bytes = std::vector<std::uint8_t>;

Error fail(const std::string& what)
{
    return makeError(ErrorCode::InvalidArgument, "NRRD: " + what);
}

std::filesystem::path fromUtf8(const std::string& s)
{
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string toUtf8(const std::filesystem::path& p)
{
    const std::u8string s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}

std::string trim(std::string_view s)
{
    std::size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b])))
        ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1])))
        --e;
    return std::string(s.substr(b, e - b));
}

std::string lower(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ---------------------------------------------------------------------------------------------------------------
// header

struct Header {
    std::map<std::string, std::string> fields; // lower-case key -> trimmed value
    std::size_t dataOffset = 0;                // first byte after the blank line ending the header
    bool endedWithBlankLine = false;

    [[nodiscard]] const std::string* find(const char* key) const
    {
        const auto it = fields.find(key);
        return it == fields.end() ? nullptr : &it->second;
    }
};

Result<Header> parseHeader(std::span<const std::byte> file)
{
    const char* text = reinterpret_cast<const char*>(file.data());
    const std::size_t size = file.size();
    std::size_t at = 0;
    auto nextLine = [&](std::string& line) {
        if (at >= size)
            return false;
        std::size_t e = at;
        while (e < size && text[e] != '\n')
            ++e;
        line.assign(text + at, e - at);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        at = e < size ? e + 1 : e;
        return true;
    };

    std::string line;
    if (!nextLine(line) || line.size() != 8 || line.compare(0, 4, "NRRD") != 0 || line[4] != '0' || line[5] != '0' ||
        line[6] != '0' || line[7] < '1' || line[7] > '5')
        return fail("not a NRRD file (bad magic)");

    Header h;
    while (nextLine(line)) {
        if (line.empty()) {
            h.endedWithBlankLine = true;
            break;
        }
        if (line[0] == '#')
            continue;
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos)
            return fail("malformed header line: " + line);
        if (colon + 1 < line.size() && line[colon + 1] == '=')
            continue; // key/value pair, not a field
        h.fields[lower(trim(std::string_view(line).substr(0, colon)))] = trim(std::string_view(line).substr(colon + 1));
    }
    h.dataOffset = at;
    return h;
}

std::vector<double> parseNumbers(const std::string& s)
{
    std::vector<double> out;
    const char* p = s.c_str();
    char* end = nullptr;
    for (;;) {
        const double v = std::strtod(p, &end);
        if (end == p)
            break;
        out.push_back(v);
        p = end;
    }
    return out;
}

/// "(1,0,0) (0,1,0) (0,0,1)" -> three vectors. "none" entries make the result fail (nullopt).
std::optional<std::vector<Vec3>> parseVectors(const std::string& s)
{
    std::vector<Vec3> out;
    std::size_t at = 0;
    while (true) {
        const std::size_t open = s.find('(', at);
        if (open == std::string::npos)
            break;
        const std::size_t close = s.find(')', open);
        if (close == std::string::npos)
            return std::nullopt;
        std::string inner = s.substr(open + 1, close - open - 1);
        std::replace(inner.begin(), inner.end(), ',', ' ');
        const auto n = parseNumbers(inner);
        if (n.size() != 3)
            return std::nullopt;
        out.push_back({n[0], n[1], n[2]});
        at = close + 1;
    }
    if (s.find("none") != std::string::npos)
        return std::nullopt;
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// sample decoding

enum class Src { I8, U8, I16, U16, I32, U32, I64, U64, F32, F64 };

constexpr std::size_t sizeOf(Src t)
{
    switch (t) {
    case Src::I8:
    case Src::U8: return 1;
    case Src::I16:
    case Src::U16: return 2;
    case Src::I32:
    case Src::U32:
    case Src::F32: return 4;
    case Src::I64:
    case Src::U64:
    case Src::F64: return 8;
    }
    return 0;
}

std::optional<Src> parseType(const std::string& name)
{
    const std::string t = lower(name);
    auto is = [&](std::initializer_list<const char*> names) {
        return std::any_of(names.begin(), names.end(), [&](const char* n) { return t == n; });
    };
    if (is({"signed char", "int8", "int8_t"}))
        return Src::I8;
    if (is({"uchar", "unsigned char", "uint8", "uint8_t"}))
        return Src::U8;
    if (is({"short", "short int", "signed short", "signed short int", "int16", "int16_t"}))
        return Src::I16;
    if (is({"ushort", "unsigned short", "unsigned short int", "uint16", "uint16_t"}))
        return Src::U16;
    if (is({"int", "signed int", "int32", "int32_t"}))
        return Src::I32;
    if (is({"uint", "unsigned int", "uint32", "uint32_t"}))
        return Src::U32;
    if (is({"longlong", "long long", "long long int", "signed long long", "signed long long int", "int64", "int64_t"}))
        return Src::I64;
    if (is({"ulonglong", "unsigned long long", "unsigned long long int", "uint64", "uint64_t"}))
        return Src::U64;
    if (is({"float"}))
        return Src::F32;
    if (is({"double"}))
        return Src::F64;
    return std::nullopt;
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

/// Collects decoded samples. uint8/int16/uint16/float32 are stored as they are; every other source type is
/// widened to float32 while tracking the value range and whether all values are integers, so `finish` can pick
/// the smallest lossless voxel type.
class SampleSink {
public:
    SampleSink(Src type, bool swap, std::size_t count) : m_type(type), m_swap(swap), m_count(count)
    {
        m_native = type == Src::U8 || type == Src::I16 || type == Src::U16 || type == Src::F32;
        m_elementOut = m_native ? sizeOf(type) : sizeof(float);
        m_out.resize(count * m_elementOut);
    }

    /// False when more samples arrive than the header announced.
    bool feed(const std::uint8_t* p, std::size_t n)
    {
        const std::size_t es = sizeOf(m_type);
        while (n > 0) {
            if (m_carryLen > 0 || n < es) {
                const std::size_t take = std::min(es - m_carryLen, n);
                std::memcpy(m_carry + m_carryLen, p, take);
                m_carryLen += take;
                p += take;
                n -= take;
                if (m_carryLen == es) {
                    m_carryLen = 0;
                    if (!convert(m_carry, 1))
                        return false;
                }
                continue;
            }
            const std::size_t whole = n / es;
            if (!convert(p, whole))
                return false;
            p += whole * es;
            n -= whole * es;
        }
        return true;
    }

    /// Text encoding: one value at a time.
    bool pushValue(double v)
    {
        if (m_written >= m_count)
            return false;
        store(v);
        return true;
    }

    [[nodiscard]] bool complete() const { return m_written == m_count && m_carryLen == 0; }
    [[nodiscard]] std::size_t written() const { return m_written; }

    struct Output {
        VoxelType type;
        std::vector<std::byte> bytes;
    };

    Output finish(bool textSource)
    {
        if (m_native && !textSource) {
            VoxelType t = VoxelType::UInt8;
            if (m_type == Src::I16)
                t = VoxelType::Int16;
            else if (m_type == Src::U16)
                t = VoxelType::UInt16;
            else if (m_type == Src::F32)
                t = VoxelType::Float32;
            return {t, std::move(m_out)};
        }
        // floats in m_out (text sources are always widened): narrow when lossless
        if (m_count > 0 && m_integral && m_lo >= -32768.0 && m_hi <= 32767.0)
            return {VoxelType::Int16, narrow<std::int16_t>()};
        if (m_count > 0 && m_integral && m_lo >= 0.0 && m_hi <= 65535.0)
            return {VoxelType::UInt16, narrow<std::uint16_t>()};
        return {VoxelType::Float32, std::move(m_out)};
    }

    /// Text sources store floats whatever the declared type, so they go through the widening path.
    void forceWidening()
    {
        m_native = false;
        m_elementOut = sizeof(float);
        m_out.assign(m_count * m_elementOut, std::byte{0});
    }

private:
    template<class T>
    std::vector<std::byte> narrow()
    {
        std::vector<std::byte> out(m_count * sizeof(T));
        for (std::size_t i = 0; i < m_count; ++i) {
            float f;
            std::memcpy(&f, m_out.data() + i * sizeof(float), sizeof(float));
            const T v = static_cast<T>(f);
            std::memcpy(out.data() + i * sizeof(T), &v, sizeof(T));
        }
        std::vector<std::byte>().swap(m_out);
        return out;
    }

    void store(double v)
    {
        // widened path only (text); native types arrive through convert()
        const float f = static_cast<float>(v);
        std::memcpy(m_out.data() + m_written * sizeof(float), &f, sizeof(float));
        track(v);
        ++m_written;
    }

    void track(double v)
    {
        m_lo = std::min(m_lo, v);
        m_hi = std::max(m_hi, v);
        if (m_integral && v != std::floor(v))
            m_integral = false;
    }

    template<class T>
    void widen(const std::uint8_t* p, std::size_t n)
    {
        std::byte* out = m_out.data() + m_written * sizeof(float);
        for (std::size_t i = 0; i < n; ++i, p += sizeof(T), out += sizeof(float)) {
            const double v = static_cast<double>(loadSwapped<T>(p, m_swap));
            const float f = static_cast<float>(v);
            std::memcpy(out, &f, sizeof(float));
            track(v);
        }
        m_written += n;
    }

    bool convert(const std::uint8_t* p, std::size_t n)
    {
        if (m_written + n > m_count)
            return false;
        if (m_native) {
            const std::size_t es = sizeOf(m_type);
            std::byte* out = m_out.data() + m_written * es;
            std::memcpy(out, p, n * es);
            if (m_swap && es > 1)
                for (std::size_t i = 0; i < n; ++i)
                    std::reverse(out + i * es, out + (i + 1) * es);
            m_written += n;
            return true;
        }
        switch (m_type) {
        case Src::I8: widen<std::int8_t>(p, n); break;
        case Src::U8: widen<std::uint8_t>(p, n); break;
        case Src::I16: widen<std::int16_t>(p, n); break;
        case Src::U16: widen<std::uint16_t>(p, n); break;
        case Src::I32: widen<std::int32_t>(p, n); break;
        case Src::U32: widen<std::uint32_t>(p, n); break;
        case Src::I64: widen<std::int64_t>(p, n); break;
        case Src::U64: widen<std::uint64_t>(p, n); break;
        case Src::F32: widen<float>(p, n); break;
        case Src::F64: widen<double>(p, n); break;
        }
        return true;
    }

    Src m_type;
    bool m_swap;
    std::size_t m_count;
    bool m_native = false;
    std::size_t m_elementOut = 0;
    std::vector<std::byte> m_out;
    std::size_t m_written = 0;
    std::uint8_t m_carry[8]{};
    std::size_t m_carryLen = 0;
    double m_lo = 1e300, m_hi = -1e300;
    bool m_integral = true;
};

// ---------------------------------------------------------------------------------------------------------------

Result<Bytes> readWholeFile(const std::string& utf8Path)
{
    std::ifstream f(fromUtf8(utf8Path), std::ios::binary | std::ios::ate);
    if (!f)
        return makeError(ErrorCode::InvalidArgument, "NRRD: cannot open " + utf8Path);
    const std::streamoff size = f.tellg();
    if (size < 0)
        return makeError(ErrorCode::InvalidArgument, "NRRD: cannot read " + utf8Path);
    Bytes bytes(static_cast<std::size_t>(size));
    f.seekg(0);
    if (!f.read(reinterpret_cast<char*>(bytes.data()), size))
        return makeError(ErrorCode::InvalidArgument, "NRRD: cannot read " + utf8Path);
    return bytes;
}

Result<std::shared_ptr<const ImageVolume>> decode(std::span<const std::byte> file, const std::string& baseDirectory)
{
    auto parsed = parseHeader(file);
    if (!parsed)
        return parsed.error();
    const Header& h = parsed.value();

    // --- layout
    const std::string* dimension = h.find("dimension");
    if (!dimension || std::atoi(dimension->c_str()) != 3)
        return fail("only 3-dimensional data is supported");
    const std::string* sizesField = h.find("sizes");
    const auto sizes = sizesField ? parseNumbers(*sizesField) : std::vector<double>{};
    if (sizes.size() != 3)
        return fail("'sizes' must list three values");
    VolumeGeometry g;
    for (std::size_t a = 0; a < 3; ++a) {
        if (!(sizes[a] >= 1.0) || sizes[a] > 2147483647.0 || sizes[a] != std::floor(sizes[a]))
            return fail("invalid 'sizes'");
        g.dims[a] = static_cast<int>(sizes[a]);
    }
    const std::uint64_t count = g.voxelCount();
    if (count > (1ull << 32))
        return fail("volume has too many voxels");

    const std::string* typeField = h.find("type");
    const auto type = typeField ? parseType(*typeField) : std::nullopt;
    if (!type)
        return fail("unsupported or missing 'type'" + (typeField ? ": " + *typeField : std::string()));

    // --- geometry
    const std::string* space = h.find("space");
    if (space) {
        const std::string s = lower(*space);
        if (s == "left-posterior-superior" || s == "lps")
            g.frame = PatientFrame::LPS;
        else if (s == "right-anterior-superior" || s == "ras")
            g.frame = PatientFrame::RAS;
        else
            return fail("unsupported 'space': " + *space + " (use left-posterior-superior or right-anterior-superior)");
    }
    if (const std::string* dirs = h.find("space directions")) {
        const auto vectors = parseVectors(*dirs);
        if (!vectors || vectors->size() != 3)
            return fail("'space directions' must give three vectors");
        for (std::size_t a = 0; a < 3; ++a) {
            const double len = length((*vectors)[a]);
            if (!(len > 0))
                return fail("zero-length 'space directions' vector");
            g.direction[a] = (*vectors)[a] * (1.0 / len);
            (a == 0 ? g.spacing.x : a == 1 ? g.spacing.y : g.spacing.z) = len;
        }
    } else if (const std::string* spacings = h.find("spacings")) {
        const auto s = parseNumbers(*spacings);
        if (s.size() != 3)
            return fail("'spacings' must list three values");
        g.spacing = {s[0], s[1], s[2]};
    }
    if (const std::string* origin = h.find("space origin")) {
        const auto v = parseVectors(*origin);
        if (!v || v->size() != 1)
            return fail("'space origin' must be one vector");
        g.origin = v->front();
    }
    if (auto valid = g.validate(); !valid)
        return fail("invalid geometry: " + valid.error().message);

    // --- data location
    std::span<const std::uint8_t> data;
    Bytes detached;
    if (const std::string* dataFile = h.find("data file")) {
        if (dataFile->find('%') != std::string::npos || dataFile->find(' ') != std::string::npos ||
            lower(*dataFile) == "list")
            return fail("'data file' lists and patterns are not supported");
        if (baseDirectory.empty())
            return fail("detached data needs a file path (use loadNrrd)");
        const std::filesystem::path path = fromUtf8(*dataFile).is_absolute()
                                               ? fromUtf8(*dataFile)
                                               : fromUtf8(baseDirectory) / fromUtf8(*dataFile);
        auto bytes = readWholeFile(toUtf8(path));
        if (!bytes)
            return bytes.error();
        detached = std::move(bytes).value();
        data = detached;
    } else {
        if (!h.endedWithBlankLine)
            return fail("no data: the header is not followed by a blank line");
        data = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(file.data()) + h.dataOffset,
                                             file.size() - h.dataOffset);
    }

    std::size_t skipLines = 0;
    if (const std::string* ls = h.find("line skip")) {
        const long v = std::atol(ls->c_str());
        if (v < 0)
            return fail("invalid 'line skip'");
        skipLines = static_cast<std::size_t>(v);
    }
    for (; skipLines > 0; --skipLines) {
        const auto nl = std::find(data.begin(), data.end(), std::uint8_t{'\n'});
        if (nl == data.end())
            return fail("'line skip' goes past the end of the data");
        data = data.subspan(static_cast<std::size_t>(nl - data.begin()) + 1);
    }
    long byteSkip = 0;
    if (const std::string* bs = h.find("byte skip"))
        byteSkip = std::atol(bs->c_str());

    // --- encoding
    const std::string encoding = lower(h.find("encoding") ? *h.find("encoding") : std::string());
    const bool isRaw = encoding == "raw", isGzip = encoding == "gzip" || encoding == "gz",
               isText = encoding == "ascii" || encoding == "text" || encoding == "txt";
    if (!isRaw && !isGzip && !isText)
        return fail("unsupported 'encoding': " + (encoding.empty() ? std::string("(missing)") : encoding) +
                    " (raw, gzip and ascii are supported)");

    bool swap = false;
    if (sizeOf(*type) > 1 && !isText) {
        const std::string endian = lower(h.find("endian") ? *h.find("endian") : std::string("little"));
        if (endian != "little" && endian != "big")
            return fail("invalid 'endian': " + endian);
        const std::uint16_t probe = 1;
        std::uint8_t first;
        std::memcpy(&first, &probe, 1);
        const bool hostLittle = first == 1;
        swap = (endian == "little") != hostLittle;
    }

    const std::size_t expectedBytes = static_cast<std::size_t>(count) * sizeOf(*type);
    SampleSink sink(*type, swap, static_cast<std::size_t>(count));

    if (isRaw) {
        if (byteSkip < 0) {
            if (data.size() < expectedBytes)
                return fail("data is shorter than the header announces");
            data = data.subspan(data.size() - expectedBytes);
        } else {
            if (static_cast<std::size_t>(byteSkip) > data.size())
                return fail("'byte skip' goes past the end of the data");
            data = data.subspan(static_cast<std::size_t>(byteSkip));
        }
        if (data.size() < expectedBytes)
            return fail("data is shorter than the header announces");
        if (!sink.feed(data.data(), expectedBytes))
            return fail("internal size mismatch");
    } else if (isGzip) {
        if (byteSkip != 0)
            return fail("'byte skip' with gzip encoding is not supported");
        bool overflow = false;
        MVX_PROFILE_ZONE("volume.gunzip");
        const std::string err = detail::gunzip(data.data(), data.size(), [&](const std::uint8_t* p, std::size_t n) {
            if (!sink.feed(p, n)) {
                overflow = true;
                return false;
            }
            return true;
        });
        if (overflow)
            return fail("gzip data is longer than the header announces");
        if (!err.empty())
            return fail(err);
        if (!sink.complete())
            return fail("gzip data is shorter than the header announces");
    } else {
        if (byteSkip > 0) {
            if (static_cast<std::size_t>(byteSkip) > data.size())
                return fail("'byte skip' goes past the end of the data");
            data = data.subspan(static_cast<std::size_t>(byteSkip));
        }
        sink.forceWidening();
        const std::string text(reinterpret_cast<const char*>(data.data()), data.size()); // NUL-terminated for strtod
        const char* p = text.c_str();
        char* end = nullptr;
        for (;;) {
            const double v = std::strtod(p, &end);
            if (end == p)
                break;
            if (!sink.pushValue(v))
                return fail("text data has more values than the header announces");
            p = end;
        }
        if (!sink.complete())
            return fail("text data has fewer values than the header announces");
    }

    MVX_PROFILE_ZONE("volume.finish");
    auto out = sink.finish(isText);
    return ImageVolume::createRaw(g, out.type, std::move(out.bytes));
}

} // namespace

Result<std::shared_ptr<const ImageVolume>> readNrrd(std::span<const std::byte> file, const std::string& baseDirectory)
{
    return decode(file, baseDirectory);
}

Result<std::shared_ptr<const ImageVolume>> loadNrrd(const std::string& utf8Path)
{
    MVX_PROFILE_ZONE("volume.loadNrrd");
    Result<Bytes> bytes = Bytes{};
    {
        MVX_PROFILE_ZONE("volume.readFile");
        bytes = readWholeFile(utf8Path);
    }
    if (!bytes)
        return bytes.error();
    const std::filesystem::path parent = fromUtf8(utf8Path).parent_path();
    // a relative path without a directory still has an (empty) parent: resolve detached data against "."
    const std::string base = parent.empty() ? std::string(".") : toUtf8(parent);
    return decode(std::as_bytes(std::span<const std::uint8_t>(bytes.value())), base);
}

} // namespace mvx
