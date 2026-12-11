// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/core/Math.hpp>

namespace mvx {

std::optional<Mat4> inverse(const Mat4& in)
{
    const auto& m = in.m;
    std::array<double, 16> inv{};

    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] +
             m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] -
             m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] +
             m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] -
              m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] -
             m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] +
             m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] -
             m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] +
              m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] +
             m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] -
             m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] +
              m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] -
              m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] -
             m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
             m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
              m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
              m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    const double det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (std::abs(det) < 1e-300)
        return std::nullopt;
    const double invDet = 1.0 / det;
    Mat4 r;
    for (std::size_t i = 0; i < 16; ++i)
        r.m[i] = inv[i] * invDet;
    return r;
}

std::optional<Transform> decompose(const Mat4& m, double tol)
{
    // Perspective row must be (0,0,0,1) for an affine matrix.
    if (std::abs(m.at(3, 0)) > tol || std::abs(m.at(3, 1)) > tol || std::abs(m.at(3, 2)) > tol ||
        std::abs(m.at(3, 3) - 1.0) > tol)
        return std::nullopt;

    Vec3 c0{m.at(0, 0), m.at(1, 0), m.at(2, 0)};
    Vec3 c1{m.at(0, 1), m.at(1, 1), m.at(2, 1)};
    Vec3 c2{m.at(0, 2), m.at(1, 2), m.at(2, 2)};
    Vec3 s{length(c0), length(c1), length(c2)};
    if (s.x < tol || s.y < tol || s.z < tol)
        return std::nullopt;

    c0 = c0 * (1.0 / s.x);
    c1 = c1 * (1.0 / s.y);
    c2 = c2 * (1.0 / s.z);

    // Shear check: the axes must be mutually orthogonal.
    const double shearTol = std::max(tol, 1e-7);
    if (std::abs(dot(c0, c1)) > shearTol || std::abs(dot(c0, c2)) > shearTol || std::abs(dot(c1, c2)) > shearTol)
        return std::nullopt;

    // Reflection: express as negative X scale.
    if (dot(cross(c0, c1), c2) < 0) {
        s.x = -s.x;
        c0 = -c0;
    }

    // Rotation matrix (columns c0,c1,c2) -> quaternion.
    const double r00 = c0.x, r10 = c0.y, r20 = c0.z;
    const double r01 = c1.x, r11 = c1.y, r21 = c1.z;
    const double r02 = c2.x, r12 = c2.y, r22 = c2.z;
    Quat q;
    const double trace = r00 + r11 + r22;
    if (trace > 0) {
        const double k = std::sqrt(trace + 1.0) * 2.0;
        q = {0.25 * k, (r21 - r12) / k, (r02 - r20) / k, (r10 - r01) / k};
    } else if (r00 > r11 && r00 > r22) {
        const double k = std::sqrt(1.0 + r00 - r11 - r22) * 2.0;
        q = {(r21 - r12) / k, 0.25 * k, (r01 + r10) / k, (r02 + r20) / k};
    } else if (r11 > r22) {
        const double k = std::sqrt(1.0 + r11 - r00 - r22) * 2.0;
        q = {(r02 - r20) / k, (r01 + r10) / k, 0.25 * k, (r12 + r21) / k};
    } else {
        const double k = std::sqrt(1.0 + r22 - r00 - r11) * 2.0;
        q = {(r10 - r01) / k, (r02 + r20) / k, (r12 + r21) / k, 0.25 * k};
    }

    Transform t;
    t.translation = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
    t.rotation = normalized(q);
    t.scale = s;
    return t;
}

Mat4 perspective(double fovY, double aspect, double n, double f)
{
    const double t = 1.0 / std::tan(fovY * 0.5);
    Mat4 r;
    r.m.fill(0.0);
    r.at(0, 0) = t / aspect;
    r.at(1, 1) = t;
    r.at(2, 2) = (f + n) / (n - f);
    r.at(2, 3) = 2.0 * f * n / (n - f);
    r.at(3, 2) = -1.0;
    return r;
}

Mat4 orthographic(double l, double r_, double b, double t, double n, double f)
{
    Mat4 r;
    r.at(0, 0) = 2.0 / (r_ - l);
    r.at(1, 1) = 2.0 / (t - b);
    r.at(2, 2) = -2.0 / (f - n);
    r.at(0, 3) = -(r_ + l) / (r_ - l);
    r.at(1, 3) = -(t + b) / (t - b);
    r.at(2, 3) = -(f + n) / (f - n);
    return r;
}

Mat4 lookAt(const Vec3& eye, const Vec3& center, const Vec3& up)
{
    const Vec3 f = normalized(center - eye);
    const Vec3 s = normalized(cross(f, up));
    const Vec3 u = cross(s, f);
    Mat4 r;
    r.at(0, 0) = s.x; r.at(0, 1) = s.y; r.at(0, 2) = s.z; r.at(0, 3) = -dot(s, eye);
    r.at(1, 0) = u.x; r.at(1, 1) = u.y; r.at(1, 2) = u.z; r.at(1, 3) = -dot(u, eye);
    r.at(2, 0) = -f.x; r.at(2, 1) = -f.y; r.at(2, 2) = -f.z; r.at(2, 3) = dot(f, eye);
    return r;
}

} // namespace mvx
