// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "KneePlan.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace mvx::examples {

namespace {

Vec3 v3(const Vec3f& p) { return {p.x, p.y, p.z}; }

struct Slab {
    Vec3 min{1e30, 1e30, 1e30}, max{-1e30, -1e30, -1e30};
    Vec3 centroid;
    std::size_t count = 0;
    void add(const Vec3& p)
    {
        min = {std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z)};
        max = {std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z)};
        centroid = centroid + p;
        ++count;
    }
    [[nodiscard]] Vec3 mid() const { return (min + max) * 0.5; }
    [[nodiscard]] Vec3 mean() const { return count ? centroid * (1.0 / double(count)) : Vec3{}; }
};

struct Range {
    double lo = 1e30, hi = -1e30;
    [[nodiscard]] double length() const { return hi - lo; }
};

Range zRange(const TriangleMesh& m)
{
    Range r;
    for (const Vec3f& p : m.positions) {
        r.lo = std::min<double>(r.lo, p.z);
        r.hi = std::max<double>(r.hi, p.z);
    }
    return r;
}

} // namespace

KneeLandmarks analyzeKnee(const TriangleMesh& femur, const TriangleMesh& tibia, bool rightSide)
{
    KneeLandmarks k;
    k.right = rightSide;
    // +x is the patient's left (LPS), so the midline lies towards +x for the right leg and towards -x for the left.
    const double medial = rightSide ? 1.0 : -1.0;

    const Range fz = zRange(femur);
    const double fl = fz.length();

    // femoral head: the most medial part of the top of the femur; the centre lies a head radius inside
    std::vector<Vec3> top;
    for (const Vec3f& p : femur.positions)
        if (p.z > fz.hi - 0.12 * fl)
            top.push_back(v3(p));
    std::sort(top.begin(), top.end(), [&](const Vec3& a, const Vec3& b) { return a.x * medial > b.x * medial; });
    Slab pole;
    for (std::size_t i = 0; i < std::max<std::size_t>(top.size() / 8, 1) && i < top.size(); ++i)
        pole.add(top[i]);
    k.femoralHead = pole.mean() + Vec3{-medial * 22.0, 0.0, -4.0};

    // distal femur: the slab of the condyles
    Slab condyles;
    for (const Vec3f& p : femur.positions)
        if (p.z < fz.lo + 0.07 * fl)
            condyles.add(v3(p));
    Slab epi;   // the widest part just above the joint line
    Vec3 medialPt, lateralPt;
    double bestMedial = -1e30, bestLateral = -1e30;
    for (const Vec3f& p : femur.positions)
        if (p.z > fz.lo + 0.03 * fl && p.z < fz.lo + 0.14 * fl) {
            if (p.x * medial > bestMedial) {
                bestMedial = p.x * medial;
                medialPt = v3(p);
            }
            if (-p.x * medial > bestLateral) {
                bestLateral = -p.x * medial;
                lateralPt = v3(p);
            }
        }
    k.medialEpicondyle = medialPt;
    k.lateralEpicondyle = lateralPt;
    const Vec3 c = condyles.mid();
    k.kneeCenter = {(medialPt.x + lateralPt.x) * 0.5, c.y, fz.lo + 0.06 * fl};
    k.distalFemur = {k.kneeCenter.x, k.kneeCenter.y, fz.lo};

    // tibia
    const Range tz = zRange(tibia);
    const double tl = tz.length();
    Slab plateau, ankle;
    for (const Vec3f& p : tibia.positions) {
        if (p.z > tz.hi - 0.06 * tl)
            plateau.add(v3(p));
        if (p.z < tz.lo + 0.05 * tl)
            ankle.add(v3(p));
    }
    k.plateauCenter = {plateau.mid().x, plateau.mid().y, tz.hi - 0.02 * tl};
    k.tibialEntry = k.plateauCenter + Vec3{0.0, -22.0, -6.0};   // anterior is -y in LPS
    k.ankleCenter = {ankle.mid().x, ankle.mid().y, tz.lo + 0.04 * tl};
    k.proximal = normalized(k.femoralHead - k.kneeCenter);
    return k;
}

ResectionPlane resectionPlane(const KneeLandmarks& k, double depthMm, double varusDegrees)
{
    const Vec3 mech = k.proximal;
    // varus tilts the cut about the antero-posterior (y) axis; for the left leg the sense flips
    const double sign = k.right ? 1.0 : -1.0;
    const Vec3 n = rotate(quatFromAxisAngle({0, 1, 0}, radians(varusDegrees) * sign), mech);
    return {k.distalFemur + mech * depthMm, normalized(n)};
}

std::vector<Vec3> tibialTrajectory(const KneeLandmarks& k)
{
    const Vec3 a = k.tibialEntry;
    const Vec3 b = k.ankleCenter;
    const Vec3 d = b - a;
    return {a, a + d * 0.35 + Vec3{4.0, 3.0, 0.0}, a + d * 0.70 + Vec3{-3.0, -2.0, 0.0}, b + Vec3{0, 0, 10.0}};
}

std::vector<Vec3> probeSamples(const TriangleMesh& femur, const KneeLandmarks& k, int count, unsigned seed, double noiseMm)
{
    std::vector<Vec3> out;
    const Range fz = zRange(femur);
    const double limit = fz.lo + 0.22 * fz.length();
    std::vector<std::size_t> tris;
    for (std::size_t t = 0; t + 2 < femur.indices.size(); t += 3) {
        const double z = (femur.positions[femur.indices[t]].z + femur.positions[femur.indices[t + 1]].z +
                          femur.positions[femur.indices[t + 2]].z) / 3.0;
        if (z < limit)
            tris.push_back(t);
    }
    if (tris.empty())
        return out;
    unsigned state = seed * 2654435761u + 12345u;
    auto rnd = [&] {
        state = state * 1664525u + 1013904223u;
        return double(state >> 8) / double(1u << 24);
    };
    const bool haveNormals = femur.normals.size() == femur.positions.size();
    (void)k;
    for (int i = 0; i < count; ++i) {
        const std::size_t t = tris[std::size_t(rnd() * double(tris.size())) % tris.size()];
        double u = rnd(), v = rnd();
        if (u + v > 1.0) {
            u = 1.0 - u;
            v = 1.0 - v;
        }
        const std::uint32_t i0 = femur.indices[t], i1 = femur.indices[t + 1], i2 = femur.indices[t + 2];
        Vec3 p = v3(femur.positions[i0]) * (1.0 - u - v) + v3(femur.positions[i1]) * u + v3(femur.positions[i2]) * v;
        Vec3 n = haveNormals ? normalized(v3(femur.normals[i0]) * (1.0 - u - v) + v3(femur.normals[i1]) * u +
                                          v3(femur.normals[i2]) * v)
                             : Vec3{};
        p = p + n * ((rnd() - 0.5) * 2.0 * noiseMm);
        out.push_back(p);
    }
    return out;
}

TriangleMesh registrationDemoSurface(const TriangleMesh& femur, const KneeLandmarks& k)
{
    TriangleMesh m = femur;
    const Vec3 pivot = k.kneeCenter;
    const Quat q = quatFromAxisAngle({0, 0, 1}, radians(2.2)) * quatFromAxisAngle({1, 0, 0}, radians(-1.4));
    const bool haveNormals = femur.normals.size() == femur.positions.size();
    for (std::size_t i = 0; i < m.positions.size(); ++i) {
        const Vec3 p = v3(femur.positions[i]);
        const Vec3 n = haveNormals ? v3(femur.normals[i]) : Vec3{};
        const double ripple = 1.3 * std::sin(p.z * 0.045 + p.x * 0.03) * std::cos(p.y * 0.05);
        const Vec3 moved = pivot + rotate(q, p + n * ripple - pivot) + Vec3{1.2, -0.8, 1.6};
        m.positions[i] = {float(moved.x), float(moved.y), float(moved.z)};
    }
    if (haveNormals)
        for (Vec3f& n : m.normals) {
            const Vec3 r = rotate(q, v3(n));
            n = {float(r.x), float(r.y), float(r.z)};
        }
    return m;
}

double mean(const std::vector<float>& v)
{
    if (v.empty())
        return 0.0;
    double s = 0;
    std::size_t n = 0;
    for (const float x : v)
        if (std::isfinite(x)) {
            s += x;
            ++n;
        }
    return n ? s / double(n) : 0.0;
}

} // namespace mvx::examples
