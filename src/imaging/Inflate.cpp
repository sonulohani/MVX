// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "Inflate.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace mvx::detail {

namespace {

constexpr std::size_t kWindow = 32768;
constexpr std::size_t kRing = 2 * kWindow; // flushed every kWindow bytes, so a match never reads overwritten data
constexpr int kMaxBits = 15;

/// Canonical Huffman code as a direct lookup table indexed by the next `bits` input bits (LSB first).
/// Entry = symbol | length << 9; 0 marks a bit pattern no code starts with.
struct Huffman {
    std::vector<std::uint16_t> table;
    int bits = 0;

    /// Over-subscribed code sets are rejected; incomplete ones are accepted (deflate allows them in a few
    /// corner cases) and fail only if the stream actually uses a missing code.
    bool build(const std::uint8_t* lengths, int count)
    {
        std::array<int, kMaxBits + 1> perLength{};
        for (int i = 0; i < count; ++i)
            ++perLength[lengths[i]];
        perLength[0] = 0;
        bits = 0;
        for (int l = 1; l <= kMaxBits; ++l)
            if (perLength[static_cast<std::size_t>(l)])
                bits = l;
        int left = 1;
        for (int l = 1; l <= kMaxBits; ++l) {
            left = (left << 1) - perLength[static_cast<std::size_t>(l)];
            if (left < 0)
                return false;
        }
        std::array<unsigned, kMaxBits + 2> next{};
        unsigned code = 0;
        for (int l = 1; l <= kMaxBits; ++l) {
            code = (code + static_cast<unsigned>(perLength[static_cast<std::size_t>(l - 1)])) << 1;
            next[static_cast<std::size_t>(l)] = code;
        }
        table.assign(std::size_t{1} << bits, 0);
        for (int sym = 0; sym < count; ++sym) {
            const int l = lengths[sym];
            if (l == 0)
                continue;
            unsigned c = next[static_cast<std::size_t>(l)]++, reversed = 0;
            for (int b = 0; b < l; ++b, c >>= 1)
                reversed = (reversed << 1) | (c & 1u);
            const auto entry = static_cast<std::uint16_t>(sym | (l << 9));
            for (std::size_t i = reversed; i < table.size(); i += std::size_t{1} << l)
                table[i] = entry;
        }
        return true;
    }
};

constexpr std::array<std::uint16_t, 29> kLengthBase = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                                       31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::array<std::uint8_t, 29> kLengthExtra = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                                       2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::array<std::uint16_t, 30> kDistBase = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
                                                     33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
                                                     1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::array<std::uint8_t, 30> kDistExtra = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                                     6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
constexpr std::array<std::uint8_t, 19> kCodeLengthOrder = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

const Huffman& fixedLiteralTable()
{
    static const Huffman h = [] {
        std::array<std::uint8_t, 288> l{};
        std::fill(l.begin(), l.begin() + 144, std::uint8_t{8});
        std::fill(l.begin() + 144, l.begin() + 256, std::uint8_t{9});
        std::fill(l.begin() + 256, l.begin() + 280, std::uint8_t{7});
        std::fill(l.begin() + 280, l.end(), std::uint8_t{8});
        Huffman t;
        t.build(l.data(), 288);
        return t;
    }();
    return h;
}

const Huffman& fixedDistanceTable()
{
    static const Huffman h = [] {
        std::array<std::uint8_t, 32> l{};
        l.fill(5);
        Huffman t;
        t.build(l.data(), 32);
        return t;
    }();
    return h;
}

class Inflater {
public:
    Inflater(const std::uint8_t* data, std::size_t size, const InflateSink& sink)
        : m_begin(data), m_p(data), m_end(data + size), m_sink(sink), m_ring(kRing)
    {
    }

    /// Empty on success. `consumed` is the number of input bytes used by the deflate stream.
    std::string run(std::size_t& consumed)
    {
        bool last = false;
        while (!last) {
            last = getBits(1) != 0;
            const unsigned type = getBits(2);
            std::string err;
            if (type == 0)
                err = stored();
            else if (type == 1)
                err = compressed(fixedLiteralTable(), fixedDistanceTable());
            else if (type == 2)
                err = dynamicBlock();
            else
                err = "invalid deflate block type";
            if (!err.empty())
                return err;
            if (truncated())
                return "unexpected end of compressed data";
        }
        if (!flush())
            return "aborted";
        dropPartialByte();
        consumed = static_cast<std::size_t>(m_p - m_begin) - buffered();
        return {};
    }

private:
    // ---- input ----
    void refill()
    {
        while (m_count <= 56) {
            if (m_p < m_end)
                m_bits |= static_cast<std::uint64_t>(*m_p++) << m_count;
            else
                ++m_padBytes; // virtual zero byte; using it makes the stream truncated
            m_count += 8;
        }
    }
    unsigned getBits(int n)
    {
        if (m_count < n)
            refill();
        const auto v = static_cast<unsigned>(m_bits & ((std::uint64_t{1} << n) - 1));
        m_bits >>= n;
        m_count -= n;
        return v;
    }
    [[nodiscard]] bool truncated() const { return m_count < m_padBytes * 8; }
    [[nodiscard]] std::size_t buffered() const { return static_cast<std::size_t>((m_count - m_padBytes * 8) / 8); }
    void dropPartialByte()
    {
        const int partial = m_count & 7;
        m_bits >>= partial;
        m_count -= partial;
    }
    int decode(const Huffman& h)
    {
        if (m_count < kMaxBits)
            refill();
        const std::uint16_t e = h.table.empty() ? std::uint16_t{0} : h.table[m_bits & ((1u << h.bits) - 1u)];
        if (!e)
            return -1;
        const int len = e >> 9;
        m_bits >>= len;
        m_count -= len;
        return e & 511;
    }

    // ---- output ----
    bool flush()
    {
        while (m_flushed < m_pos) {
            const std::size_t at = static_cast<std::size_t>(m_flushed & (kRing - 1));
            const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(m_pos - m_flushed), kRing - at);
            if (!m_sink(m_ring.data() + at, n))
                return false;
            m_flushed += n;
        }
        return true;
    }

    // ---- blocks ----
    std::string stored()
    {
        dropPartialByte();
        const unsigned len = getBits(16), nlen = getBits(16);
        if (truncated())
            return "unexpected end of compressed data";
        if ((len ^ 0xFFFFu) != nlen)
            return "corrupt stored block";
        // give the whole bytes still in the bit buffer back to the input, then copy directly
        m_p -= buffered();
        m_bits = 0;
        m_count = 0;
        m_padBytes = 0;
        if (static_cast<std::size_t>(m_end - m_p) < len)
            return "unexpected end of compressed data";
        for (unsigned i = 0; i < len; ++i) {
            m_ring[static_cast<std::size_t>(m_pos++ & (kRing - 1))] = *m_p++;
            if (m_pos - m_flushed >= kWindow && !flush())
                return "aborted";
        }
        return {};
    }

    std::string dynamicBlock()
    {
        const int nlen = static_cast<int>(getBits(5)) + 257;
        const int ndist = static_cast<int>(getBits(5)) + 1;
        const int ncode = static_cast<int>(getBits(4)) + 4;
        if (nlen > 286 || ndist > 30)
            return "corrupt dynamic block header";
        std::array<std::uint8_t, 19> codeLengths{};
        for (int i = 0; i < ncode; ++i)
            codeLengths[kCodeLengthOrder[static_cast<std::size_t>(i)]] = static_cast<std::uint8_t>(getBits(3));
        Huffman lengthCode;
        if (!lengthCode.build(codeLengths.data(), 19))
            return "corrupt code length table";
        std::array<std::uint8_t, 286 + 30> lengths{};
        int i = 0;
        while (i < nlen + ndist) {
            const int sym = decode(lengthCode);
            if (sym < 0 || truncated())
                return "corrupt code length data";
            if (sym < 16) {
                lengths[static_cast<std::size_t>(i++)] = static_cast<std::uint8_t>(sym);
                continue;
            }
            std::uint8_t value = 0;
            int repeat;
            if (sym == 16) {
                if (i == 0)
                    return "corrupt code length data";
                value = lengths[static_cast<std::size_t>(i - 1)];
                repeat = 3 + static_cast<int>(getBits(2));
            } else if (sym == 17) {
                repeat = 3 + static_cast<int>(getBits(3));
            } else {
                repeat = 11 + static_cast<int>(getBits(7));
            }
            if (i + repeat > nlen + ndist)
                return "corrupt code length data";
            while (repeat--)
                lengths[static_cast<std::size_t>(i++)] = value;
        }
        if (lengths[256] == 0)
            return "dynamic block has no end-of-block code";
        Huffman literal, distance;
        if (!literal.build(lengths.data(), nlen) || !distance.build(lengths.data() + nlen, ndist))
            return "corrupt Huffman table";
        return compressed(literal, distance);
    }

    /// Appends `len` bytes starting `dist` bytes back. The fast paths avoid the per-byte ring masking when neither
    /// range crosses the end of the ring (the ring is larger than dist + len, so the two ranges never alias
    /// unless dist < len, which is the run-length case handled byte by byte).
    void copyMatch(unsigned len, unsigned dist)
    {
        const std::size_t dst = static_cast<std::size_t>(m_pos & (kRing - 1));
        const std::size_t src = static_cast<std::size_t>((m_pos - dist) & (kRing - 1));
        std::uint8_t* ring = m_ring.data();
        if (dst + len <= kRing && src + len <= kRing) {
            if (dist >= len) {
                std::memcpy(ring + dst, ring + src, len);
            } else if (dist == 1) {
                std::memset(ring + dst, ring[src], len);
            } else {
                for (unsigned k = 0; k < len; ++k)
                    ring[dst + k] = ring[src + k];
            }
        } else {
            for (unsigned k = 0; k < len; ++k)
                ring[(dst + k) & (kRing - 1)] = ring[(src + k) & (kRing - 1)];
        }
        m_pos += len;
    }

    std::string compressed(const Huffman& literal, const Huffman& distance)
    {
        for (;;) {
            if (m_count < 48)
                refill(); // enough for a literal/length code, its extra bits, a distance code and its extra bits
            const int sym = decode(literal);
            if (sym < 0)
                return "corrupt compressed data";
            if (sym < 256) {
                m_ring[static_cast<std::size_t>(m_pos++ & (kRing - 1))] = static_cast<std::uint8_t>(sym);
            } else if (sym == 256) {
                return {};
            } else {
                const int li = sym - 257;
                if (li >= 29)
                    return "corrupt compressed data";
                const unsigned len = kLengthBase[static_cast<std::size_t>(li)] + getBits(kLengthExtra[static_cast<std::size_t>(li)]);
                const int ds = decode(distance);
                if (ds < 0 || ds >= 30)
                    return "corrupt compressed data";
                const unsigned dist = kDistBase[static_cast<std::size_t>(ds)] + getBits(kDistExtra[static_cast<std::size_t>(ds)]);
                if (dist > m_pos)
                    return "match reaches before the start of the data";
                copyMatch(len, dist);
            }
            if (truncated())
                return "unexpected end of compressed data";
            if (m_pos - m_flushed >= kWindow && !flush())
                return "aborted";
        }
    }

    const std::uint8_t* m_begin;
    const std::uint8_t* m_p;
    const std::uint8_t* m_end;
    const InflateSink& m_sink;
    std::vector<std::uint8_t> m_ring;
    std::uint64_t m_pos = 0, m_flushed = 0;
    std::uint64_t m_bits = 0;
    int m_count = 0;    ///< valid bits in m_bits (including virtual padding)
    int m_padBytes = 0; ///< virtual zero bytes appended after the end of the input
};

/// CRC-32 (IEEE) lookup tables for slicing-by-8: table[0] is the classic byte table, table[k][b] is the CRC
/// of byte b followed by k zero bytes.
const std::array<std::array<std::uint32_t, 256>, 8>& crcTables()
{
    static const auto tables = [] {
        std::array<std::array<std::uint32_t, 256>, 8> t{};
        for (std::uint32_t n = 0; n < 256; ++n) {
            std::uint32_t c = n;
            for (int k = 0; k < 8; ++k)
                c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[0][n] = c;
        }
        for (std::size_t k = 1; k < 8; ++k)
            for (std::size_t n = 0; n < 256; ++n)
                t[k][n] = (t[k - 1][n] >> 8) ^ t[0][t[k - 1][n] & 0xFFu];
        return t;
    }();
    return tables;
}

/// Advances the running (pre-inverted) CRC over `n` bytes, eight at a time.
std::uint32_t crcUpdate(const std::array<std::array<std::uint32_t, 256>, 8>& t, std::uint32_t crc, const std::uint8_t* p,
                        std::size_t n)
{
    for (; n >= 8; n -= 8, p += 8) {
        // Byte-composed little-endian loads: compilers fold them into one load on little-endian targets.
        std::uint32_t lo = static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 |
                           static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
        const std::uint32_t hi = static_cast<std::uint32_t>(p[4]) | static_cast<std::uint32_t>(p[5]) << 8 |
                                 static_cast<std::uint32_t>(p[6]) << 16 | static_cast<std::uint32_t>(p[7]) << 24;
        lo ^= crc;
        crc = t[7][lo & 0xFFu] ^ t[6][(lo >> 8) & 0xFFu] ^ t[5][(lo >> 16) & 0xFFu] ^ t[4][lo >> 24] ^ t[3][hi & 0xFFu] ^
              t[2][(hi >> 8) & 0xFFu] ^ t[1][(hi >> 16) & 0xFFu] ^ t[0][hi >> 24];
    }
    for (; n > 0; --n, ++p)
        crc = t[0][(crc ^ *p) & 0xFFu] ^ (crc >> 8);
    return crc;
}

} // namespace

std::string gunzip(const std::uint8_t* data, std::size_t size, const InflateSink& sink)
{
    if (size < 18 || data[0] != 0x1f || data[1] != 0x8b)
        return "not a gzip stream";
    if (data[2] != 8)
        return "unsupported gzip compression method";
    const unsigned flags = data[3];
    std::size_t at = 10;
    auto skipZeroTerminated = [&] {
        while (at < size && data[at] != 0)
            ++at;
        ++at;
    };
    if (flags & 4) { // FEXTRA
        if (at + 2 > size)
            return "truncated gzip header";
        at += 2 + (static_cast<std::size_t>(data[at]) | (static_cast<std::size_t>(data[at + 1]) << 8));
    }
    if (flags & 8)
        skipZeroTerminated(); // FNAME
    if (flags & 16)
        skipZeroTerminated(); // FCOMMENT
    if (flags & 2)
        at += 2; // FHCRC
    if (at + 8 > size)
        return "truncated gzip header";

    std::uint32_t crc = 0xFFFFFFFFu;
    std::uint64_t total = 0;
    const auto& table = crcTables();
    const InflateSink counting = [&](const std::uint8_t* p, std::size_t n) {
        crc = crcUpdate(table, crc, p, n);
        total += n;
        return sink(p, n);
    };
    Inflater inflater(data + at, size - at, counting);
    std::size_t consumed = 0;
    if (std::string err = inflater.run(consumed); !err.empty())
        return err;
    at += consumed;
    if (at + 8 > size)
        return "truncated gzip trailer";
    auto le32 = [&](std::size_t o) {
        return static_cast<std::uint32_t>(data[o]) | (static_cast<std::uint32_t>(data[o + 1]) << 8) |
               (static_cast<std::uint32_t>(data[o + 2]) << 16) | (static_cast<std::uint32_t>(data[o + 3]) << 24);
    };
    if ((crc ^ 0xFFFFFFFFu) != le32(at))
        return "gzip checksum mismatch (corrupt data)";
    if (static_cast<std::uint32_t>(total) != le32(at + 4))
        return "gzip size mismatch (corrupt data)";
    return {};
}

} // namespace mvx::detail
