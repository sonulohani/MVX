// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Conventions (see docs/medical_coordinates.md):
//   * right-handed, millimetres, radians
//   * column vectors, p' = M * p
//   * Mat4 is column-major: element (row, col) lives at m[col * 4 + row]
//   * Quat is (w, x, y, z), Hamilton, unit length when used as a rotation
//   * Transform composes as T * R * S

#include <array>
#include <cmath>
#include <optional>

#include <mvx/core/Export.hpp>

namespace mvx {

inline constexpr double kPi = 3.14159265358979323846;
[[nodiscard]] constexpr double radians(double deg) noexcept { return deg * kPi / 180.0; }
[[nodiscard]] constexpr double degrees(double rad) noexcept { return rad * 180.0 / kPi; }

struct Vec3 {
    double x = 0, y = 0, z = 0;
    friend constexpr bool operator==(const Vec3&, const Vec3&) = default;
    constexpr Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator-() const { return {-x, -y, -z}; }
    constexpr Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
};
[[nodiscard]] constexpr double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
[[nodiscard]] constexpr Vec3 cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
[[nodiscard]] inline double length(const Vec3& v) { return std::sqrt(dot(v, v)); }
[[nodiscard]] inline Vec3 normalized(const Vec3& v)
{
    const double l = length(v);
    return l > 0 ? v * (1.0 / l) : Vec3{};
}

struct Vec4 {
    double x = 0, y = 0, z = 0, w = 0;
    friend constexpr bool operator==(const Vec4&, const Vec4&) = default;
};

struct Vec3f {
    float x = 0, y = 0, z = 0;
    friend constexpr bool operator==(const Vec3f&, const Vec3f&) = default;
};
struct Vec4f {
    float x = 0, y = 0, z = 0, w = 0;
    friend constexpr bool operator==(const Vec4f&, const Vec4f&) = default;
};

/// Column-major single-precision matrix; layout-compatible with GLSL mat4.
struct Mat4f {
    std::array<float, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    friend constexpr bool operator==(const Mat4f&, const Mat4f&) = default;
};

struct Quat {
    double w = 1, x = 0, y = 0, z = 0;
    friend constexpr bool operator==(const Quat&, const Quat&) = default;
};

[[nodiscard]] inline Quat operator*(const Quat& a, const Quat& b)
{
    return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
            a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}
[[nodiscard]] inline Quat conjugate(const Quat& q) { return {q.w, -q.x, -q.y, -q.z}; }
[[nodiscard]] inline Quat normalized(const Quat& q)
{
    const double l = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return l > 0 ? Quat{q.w / l, q.x / l, q.y / l, q.z / l} : Quat{};
}
[[nodiscard]] inline Quat quatFromAxisAngle(const Vec3& axis, double angleRad)
{
    const Vec3 a = normalized(axis);
    const double s = std::sin(angleRad * 0.5);
    return {std::cos(angleRad * 0.5), a.x * s, a.y * s, a.z * s};
}
/// Rotates v by the unit quaternion q (q v q^-1).
[[nodiscard]] inline Vec3 rotate(const Quat& q, const Vec3& v)
{
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = cross(u, v) * 2.0;
    return v + t * q.w + cross(u, t);
}

struct Mat4 {
    std::array<double, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    [[nodiscard]] constexpr double& at(int row, int col) { return m[static_cast<std::size_t>(col * 4 + row)]; }
    [[nodiscard]] constexpr double at(int row, int col) const { return m[static_cast<std::size_t>(col * 4 + row)]; }
    friend constexpr bool operator==(const Mat4&, const Mat4&) = default;
};

[[nodiscard]] inline Mat4 operator*(const Mat4& a, const Mat4& b)
{
    Mat4 c;
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row) {
            double s = 0;
            for (int k = 0; k < 4; ++k)
                s += a.at(row, k) * b.at(k, col);
            c.at(row, col) = s;
        }
    return c;
}
[[nodiscard]] inline Vec4 operator*(const Mat4& a, const Vec4& v)
{
    return {a.at(0, 0) * v.x + a.at(0, 1) * v.y + a.at(0, 2) * v.z + a.at(0, 3) * v.w,
            a.at(1, 0) * v.x + a.at(1, 1) * v.y + a.at(1, 2) * v.z + a.at(1, 3) * v.w,
            a.at(2, 0) * v.x + a.at(2, 1) * v.y + a.at(2, 2) * v.z + a.at(2, 3) * v.w,
            a.at(3, 0) * v.x + a.at(3, 1) * v.y + a.at(3, 2) * v.z + a.at(3, 3) * v.w};
}
/// Applies the affine part to a point (w = 1, no perspective divide).
[[nodiscard]] inline Vec3 transformPoint(const Mat4& a, const Vec3& p)
{
    const Vec4 r = a * Vec4{p.x, p.y, p.z, 1.0};
    return {r.x, r.y, r.z};
}
/// Applies the linear part to a direction (w = 0).
[[nodiscard]] inline Vec3 transformVector(const Mat4& a, const Vec3& v)
{
    const Vec4 r = a * Vec4{v.x, v.y, v.z, 0.0};
    return {r.x, r.y, r.z};
}

[[nodiscard]] inline Mat4 translation(const Vec3& t)
{
    Mat4 r;
    r.at(0, 3) = t.x;
    r.at(1, 3) = t.y;
    r.at(2, 3) = t.z;
    return r;
}
[[nodiscard]] inline Mat4 scaling(const Vec3& s)
{
    Mat4 r;
    r.at(0, 0) = s.x;
    r.at(1, 1) = s.y;
    r.at(2, 2) = s.z;
    return r;
}
[[nodiscard]] inline Mat4 rotation(const Quat& qin)
{
    const Quat q = normalized(qin);
    Mat4 r;
    r.at(0, 0) = 1 - 2 * (q.y * q.y + q.z * q.z);
    r.at(0, 1) = 2 * (q.x * q.y - q.z * q.w);
    r.at(0, 2) = 2 * (q.x * q.z + q.y * q.w);
    r.at(1, 0) = 2 * (q.x * q.y + q.z * q.w);
    r.at(1, 1) = 1 - 2 * (q.x * q.x + q.z * q.z);
    r.at(1, 2) = 2 * (q.y * q.z - q.x * q.w);
    r.at(2, 0) = 2 * (q.x * q.z - q.y * q.w);
    r.at(2, 1) = 2 * (q.y * q.z + q.x * q.w);
    r.at(2, 2) = 1 - 2 * (q.x * q.x + q.y * q.y);
    return r;
}

/// General 4x4 inverse; nullopt when singular.
[[nodiscard]] MVX_CORE_EXPORT std::optional<Mat4> inverse(const Mat4& m);

[[nodiscard]] inline Mat4f toFloat(const Mat4& m)
{
    Mat4f r;
    for (std::size_t i = 0; i < 16; ++i)
        r.m[i] = static_cast<float>(m.m[i]);
    return r;
}
[[nodiscard]] inline Vec3f toFloat(const Vec3& v)
{
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

/// Translation * Rotation * Scale.
struct Transform {
    Vec3 translation;
    Quat rotation;
    Vec3 scale{1, 1, 1};

    friend constexpr bool operator==(const Transform&, const Transform&) = default;

    [[nodiscard]] Mat4 toMatrix() const
    {
        return mvx::translation(translation) * mvx::rotation(rotation) * mvx::scaling(scale);
    }
    [[nodiscard]] static Transform fromTranslation(const Vec3& t) { return Transform{t, {}, {1, 1, 1}}; }
};

/// Splits an affine matrix into TRS. Returns nullopt when the matrix contains
/// shear, perspective, or a degenerate (zero) scale, because TRS cannot
/// represent it. Negative determinants are expressed as a negative X scale.
[[nodiscard]] MVX_CORE_EXPORT std::optional<Transform> decompose(const Mat4& m, double tolerance = 1e-9);

/// Right-handed perspective, OpenGL clip convention (z in [-1, 1]).
/// The rendering layer applies the backend clip-space correction on top.
[[nodiscard]] MVX_CORE_EXPORT Mat4 perspective(double fovYRadians, double aspect, double nearPlane, double farPlane);
/// Right-handed orthographic, OpenGL clip convention.
[[nodiscard]] MVX_CORE_EXPORT Mat4 orthographic(double left, double right, double bottom, double top,
                                                double nearPlane, double farPlane);
/// View matrix looking from eye to center (camera looks along -Z).
[[nodiscard]] MVX_CORE_EXPORT Mat4 lookAt(const Vec3& eye, const Vec3& center, const Vec3& up);

[[nodiscard]] inline bool nearlyEqual(const Mat4& a, const Mat4& b, double eps = 1e-9)
{
    for (std::size_t i = 0; i < 16; ++i)
        if (std::abs(a.m[i] - b.m[i]) > eps)
            return false;
    return true;
}

} // namespace mvx
