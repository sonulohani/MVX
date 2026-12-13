// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/annotation/SurfaceDistance.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <thread>

namespace mvx {

namespace {

struct V {
    double x, y, z;
};
inline V sub(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline double dotv(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V crossv(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

struct Tri {
    V a, b, c;
    V normal;   ///< unit, zero for degenerate triangles
};

/// Closest point of triangle abc to p (Ericson, Real-Time Collision Detection).
V closestPointOnTriangle(V p, const Tri& t)
{
    const V ab = sub(t.b, t.a), ac = sub(t.c, t.a), ap = sub(p, t.a);
    const double d1 = dotv(ab, ap), d2 = dotv(ac, ap);
    if (d1 <= 0 && d2 <= 0)
        return t.a;
    const V bp = sub(p, t.b);
    const double d3 = dotv(ab, bp), d4 = dotv(ac, bp);
    if (d3 >= 0 && d4 <= d3)
        return t.b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        const double v = d1 / (d1 - d3);
        return {t.a.x + ab.x * v, t.a.y + ab.y * v, t.a.z + ab.z * v};
    }
    const V cp = sub(p, t.c);
    const double d5 = dotv(ab, cp), d6 = dotv(ac, cp);
    if (d6 >= 0 && d5 <= d6)
        return t.c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        const double w = d2 / (d2 - d6);
        return {t.a.x + ac.x * w, t.a.y + ac.y * w, t.a.z + ac.z * w};
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return {t.b.x + (t.c.x - t.b.x) * w, t.b.y + (t.c.y - t.b.y) * w, t.b.z + (t.c.z - t.b.z) * w};
    }
    const double denom = 1.0 / (va + vb + vc);
    const double v = vb * denom, w = vc * denom;
    return {t.a.x + ab.x * v + ac.x * w, t.a.y + ab.y * v + ac.y * w, t.a.z + ab.z * v + ac.z * w};
}

struct Node {
    double lo[3], hi[3];
    int left = -1, right = -1;      ///< children, or -1
    int first = 0, count = 0;       ///< leaf: range into the triangle order
};

class Bvh {
public:
    explicit Bvh(const TriangleMesh& m)
    {
        const std::size_t n = m.indices.size() / 3;
        m_tris.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            const Vec3f &a = m.positions[m.indices[3 * i]], &b = m.positions[m.indices[3 * i + 1]],
                        &c = m.positions[m.indices[3 * i + 2]];
            Tri t{{a.x, a.y, a.z}, {b.x, b.y, b.z}, {c.x, c.y, c.z}, {0, 0, 0}};
            V nrm = crossv(sub(t.b, t.a), sub(t.c, t.a));
            const double l = std::sqrt(dotv(nrm, nrm));
            if (l > 0)
                t.normal = {nrm.x / l, nrm.y / l, nrm.z / l};
            m_tris.push_back(t);
        }
        m_order.resize(n);
        std::iota(m_order.begin(), m_order.end(), 0);
        if (n > 0) {
            m_nodes.reserve(2 * n / 4 + 2);
            build(0, static_cast<int>(n));
        }
    }

    struct Hit {
        double distance2 = std::numeric_limits<double>::max();
        const Tri* tri = nullptr;
        V point{0, 0, 0};
    };

    [[nodiscard]] Hit nearest(V p) const
    {
        Hit best;
        if (m_nodes.empty())
            return best;
        int stack[96];
        int sp = 0;
        stack[sp++] = 0;
        while (sp > 0) {
            const Node& n = m_nodes[std::size_t(stack[--sp])];
            if (boxDistance2(n, p) >= best.distance2)
                continue;
            if (n.left < 0) {
                for (int i = n.first; i < n.first + n.count; ++i) {
                    const Tri& t = m_tris[std::size_t(m_order[std::size_t(i)])];
                    const V q = closestPointOnTriangle(p, t);
                    const V d = sub(p, q);
                    const double d2 = dotv(d, d);
                    if (d2 < best.distance2)
                        best = {d2, &t, q};
                }
            } else {
                // visit the nearer child first (pushed last)
                const double dl = boxDistance2(m_nodes[std::size_t(n.left)], p);
                const double dr = boxDistance2(m_nodes[std::size_t(n.right)], p);
                if (sp + 2 >= 96)
                    continue;
                if (dl < dr) {
                    stack[sp++] = n.right;
                    stack[sp++] = n.left;
                } else {
                    stack[sp++] = n.left;
                    stack[sp++] = n.right;
                }
            }
        }
        return best;
    }

private:
    static double boxDistance2(const Node& n, V p)
    {
        const double q[3] = {p.x, p.y, p.z};
        double d2 = 0;
        for (int k = 0; k < 3; ++k) {
            const double d = std::max({n.lo[k] - q[k], 0.0, q[k] - n.hi[k]});
            d2 += d * d;
        }
        return d2;
    }

    int build(int first, int last)
    {
        const int index = static_cast<int>(m_nodes.size());
        m_nodes.emplace_back();
        Node node;
        for (int k = 0; k < 3; ++k) {
            node.lo[k] = std::numeric_limits<double>::max();
            node.hi[k] = std::numeric_limits<double>::lowest();
        }
        double clo[3] = {node.lo[0], node.lo[1], node.lo[2]}, chi[3] = {node.hi[0], node.hi[1], node.hi[2]};
        for (int i = first; i < last; ++i) {
            const Tri& t = m_tris[std::size_t(m_order[std::size_t(i)])];
            for (const V& v : {t.a, t.b, t.c}) {
                const double q[3] = {v.x, v.y, v.z};
                for (int k = 0; k < 3; ++k) {
                    node.lo[k] = std::min(node.lo[k], q[k]);
                    node.hi[k] = std::max(node.hi[k], q[k]);
                }
            }
            const double c[3] = {(t.a.x + t.b.x + t.c.x) / 3, (t.a.y + t.b.y + t.c.y) / 3, (t.a.z + t.b.z + t.c.z) / 3};
            for (int k = 0; k < 3; ++k) {
                clo[k] = std::min(clo[k], c[k]);
                chi[k] = std::max(chi[k], c[k]);
            }
        }
        if (last - first <= 4) {
            node.first = first;
            node.count = last - first;
            m_nodes[std::size_t(index)] = node;
            return index;
        }
        int axis = 0;
        for (int k = 1; k < 3; ++k)
            if (chi[k] - clo[k] > chi[axis] - clo[axis])
                axis = k;
        const int mid = (first + last) / 2;
        auto centroid = [&](int tri) {
            const Tri& t = m_tris[std::size_t(tri)];
            const double c[3] = {t.a.x + t.b.x + t.c.x, t.a.y + t.b.y + t.c.y, t.a.z + t.b.z + t.c.z};
            return c[axis];
        };
        std::nth_element(m_order.begin() + first, m_order.begin() + mid, m_order.begin() + last,
                         [&](int a, int b) { return centroid(a) < centroid(b); });
        node.left = build(first, mid);
        node.right = build(mid, last);
        m_nodes[std::size_t(index)] = node;
        return index;
    }

    std::vector<Tri> m_tris;
    std::vector<int> m_order;
    std::vector<Node> m_nodes;
};

} // namespace

std::vector<float> surfaceDistances(std::span<const Vec3f> points, const TriangleMesh& reference,
                                    const SurfaceDistanceOptions& options)
{
    std::vector<float> out(points.size(), std::numeric_limits<float>::quiet_NaN());
    if (reference.indices.size() < 3 || reference.positions.empty() || points.empty())
        return out;
    const Bvh bvh(reference);
    const unsigned workers = std::clamp<unsigned>(std::thread::hardware_concurrency(), 1u, 32u);
    auto work = [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            const V p{points[i].x, points[i].y, points[i].z};
            const auto hit = bvh.nearest(p);
            if (!hit.tri)
                continue;
            double d = std::sqrt(hit.distance2);
            if (options.signedDistance && dotv(sub(p, hit.point), hit.tri->normal) < 0)
                d = -d;
            out[i] = static_cast<float>(d);
        }
    };
    if (workers == 1 || points.size() < 2048) {
        work(0, points.size());
        return out;
    }
    std::vector<std::thread> threads;
    const std::size_t chunk = (points.size() + workers - 1) / workers;
    for (unsigned w = 0; w < workers; ++w) {
        const std::size_t b = w * chunk, e = std::min(points.size(), b + chunk);
        if (b < e)
            threads.emplace_back(work, b, e);
    }
    for (auto& t : threads)
        t.join();
    return out;
}

std::vector<float> surfaceDistances(const TriangleMesh& source, const TriangleMesh& reference,
                                    const SurfaceDistanceOptions& options)
{
    return surfaceDistances(std::span<const Vec3f>(source.positions), reference, options);
}

} // namespace mvx
