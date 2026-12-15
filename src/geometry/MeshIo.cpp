// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/geometry/MeshIo.hpp>
#include <mvx/core/Profiler.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace mvx {

namespace {

constexpr std::size_t kBinaryHeader = 80;
constexpr std::size_t kBinaryTriangle = 50; // normal + 3 vertices + attribute word

[[nodiscard]] float readFloat(const char* p)
{
    float f;
    std::memcpy(&f, p, sizeof f); // STL is little endian; so is every supported host
    return f;
}

void addTriangle(TriangleMesh& m, const Vec3f& a, const Vec3f& b, const Vec3f& c)
{
    const auto base = static_cast<std::uint32_t>(m.positions.size());
    m.positions.insert(m.positions.end(), {a, b, c});
    m.indices.insert(m.indices.end(), {base, base + 1, base + 2});
}

[[nodiscard]] Result<TriangleMesh> parseBinary(const std::string& data)
{
    std::uint32_t count;
    std::memcpy(&count, data.data() + kBinaryHeader, sizeof count);
    TriangleMesh m;
    m.positions.reserve(std::size_t(count) * 3);
    m.indices.reserve(std::size_t(count) * 3);
    const char* p = data.data() + kBinaryHeader + 4;
    for (std::uint32_t t = 0; t < count; ++t, p += kBinaryTriangle) {
        Vec3f v[3];
        for (int k = 0; k < 3; ++k) {
            const char* q = p + 12 + 12 * k;
            v[k] = {readFloat(q), readFloat(q + 4), readFloat(q + 8)};
        }
        addTriangle(m, v[0], v[1], v[2]);
    }
    return m;
}

[[nodiscard]] Result<TriangleMesh> parseAscii(const std::string& data)
{
    std::istringstream in(data);
    TriangleMesh m;
    std::string word;
    Vec3f v[3];
    int have = 0;
    while (in >> word) {
        if (word != "vertex")
            continue;
        Vec3f p;
        if (!(in >> p.x >> p.y >> p.z))
            return makeError(ErrorCode::InvalidArgument, "malformed vertex in ASCII STL");
        v[have++] = p;
        if (have == 3) {
            addTriangle(m, v[0], v[1], v[2]);
            have = 0;
        }
    }
    if (have != 0 || m.indices.empty())
        return makeError(ErrorCode::InvalidArgument, "ASCII STL has no complete triangles");
    return m;
}

struct PosKey {
    std::uint32_t x, y, z;
    bool operator==(const PosKey&) const = default;
};
struct PosHash {
    std::size_t operator()(const PosKey& k) const noexcept
    {
        std::size_t h = k.x;
        h = h * 0x9e3779b1u + k.y;
        h = h * 0x9e3779b1u + k.z;
        return h;
    }
};
[[nodiscard]] PosKey keyOf(const Vec3f& p)
{
    // +0.0 and -0.0 must weld together.
    const float x = p.x + 0.0f, y = p.y + 0.0f, z = p.z + 0.0f;
    PosKey k;
    std::memcpy(&k.x, &x, 4);
    std::memcpy(&k.y, &y, 4);
    std::memcpy(&k.z, &z, 4);
    return k;
}

[[nodiscard]] Vec3 toDouble(const Vec3f& v) { return {v.x, v.y, v.z}; }

/// Unnormalised face normal (length = 2 * area).
[[nodiscard]] Vec3 faceNormal(const TriangleMesh& m, std::size_t tri)
{
    const Vec3 a = toDouble(m.positions[m.indices[tri * 3]]);
    const Vec3 b = toDouble(m.positions[m.indices[tri * 3 + 1]]);
    const Vec3 c = toDouble(m.positions[m.indices[tri * 3 + 2]]);
    return cross(b - a, c - a);
}

} // namespace

Result<TriangleMesh> loadStl(const std::string& path)
{
    MVX_PROFILE_ZONE("mesh.loadStl");
    std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
    if (!file)
        return makeError(ErrorCode::InvalidArgument, "cannot open STL file: " + path);
    std::string data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    // A binary file's size is fully determined by its triangle count; that is a safer
    // test than the "solid" prefix, which some binary writers also put in the header.
    if (data.size() >= kBinaryHeader + 4) {
        std::uint32_t count;
        std::memcpy(&count, data.data() + kBinaryHeader, sizeof count);
        if (data.size() == kBinaryHeader + 4 + std::size_t(count) * kBinaryTriangle) {
            auto mesh = parseBinary(data);
            if (mesh && mesh->indices.empty())
                return makeError(ErrorCode::InvalidArgument, "STL file contains no triangles: " + path);
            return mesh;
        }
    }
    return parseAscii(data);
}

TriangleMesh weldVertices(const TriangleMesh& mesh)
{
    MVX_PROFILE_ZONE("mesh.weldVertices");
    TriangleMesh out;
    std::unordered_map<PosKey, std::uint32_t, PosHash> seen;
    seen.reserve(mesh.positions.size());
    std::vector<std::uint32_t> remap(mesh.positions.size());
    for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
        const auto [it, inserted] = seen.try_emplace(keyOf(mesh.positions[i]),
                                                     static_cast<std::uint32_t>(out.positions.size()));
        if (inserted)
            out.positions.push_back(mesh.positions[i]);
        remap[i] = it->second;
    }
    out.indices.reserve(mesh.indices.size());
    for (auto i : mesh.indices)
        out.indices.push_back(remap[i]);
    return out;
}

TriangleMesh withNormals(const TriangleMesh& input, NormalMode mode, double creaseAngleDegrees)
{
    MVX_PROFILE_ZONE("mesh.withNormals");
    TriangleMesh welded = weldVertices(input);
    if (mode == NormalMode::Vertex) {
        welded.computeNormals();
        return welded;
    }

    const std::size_t triCount = welded.triangleCount();
    std::vector<Vec3> fn(triCount); // unit face normals (zero for degenerate triangles)
    std::vector<Vec3> area(triCount); // unnormalised, for area weighting
    for (std::size_t t = 0; t < triCount; ++t) {
        area[t] = faceNormal(welded, t);
        fn[t] = normalized(area[t]);
    }

    // Face-vertex adjacency: triangles incident to each welded vertex (CSR layout).
    std::vector<std::uint32_t> start(welded.positions.size() + 1, 0);
    for (auto i : welded.indices)
        ++start[i + 1];
    for (std::size_t i = 0; i < welded.positions.size(); ++i)
        start[i + 1] += start[i];
    std::vector<std::uint32_t> incident(welded.indices.size());
    {
        auto cursor = start;
        for (std::size_t c = 0; c < welded.indices.size(); ++c)
            incident[cursor[welded.indices[c]]++] = static_cast<std::uint32_t>(c / 3);
    }

    const double minDot = std::cos(radians(creaseAngleDegrees));
    TriangleMesh out;
    out.positions.reserve(welded.indices.size());
    out.normals.reserve(welded.indices.size());
    out.indices.reserve(welded.indices.size());
    for (std::size_t c = 0; c < welded.indices.size(); ++c) {
        const std::size_t tri = c / 3;
        const std::uint32_t v = welded.indices[c];
        Vec3 n = fn[tri];
        if (mode == NormalMode::FaceVertex) {
            Vec3 sum{};
            for (std::uint32_t k = start[v]; k < start[v + 1]; ++k) {
                const std::size_t other = incident[k];
                if (other == tri || dot(fn[tri], fn[other]) >= minDot)
                    sum = sum + area[other];
            }
            n = normalized(sum);
        }
        if (length(n) == 0.0)
            n = {0, 0, 1}; // degenerate triangle with nothing to borrow from
        out.positions.push_back(welded.positions[v]);
        out.normals.push_back(toFloat(n));
        out.indices.push_back(static_cast<std::uint32_t>(c));
    }
    return out;
}

} // namespace mvx
