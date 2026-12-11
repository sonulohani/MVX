// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/volume/TransferFunction.hpp>

#include <algorithm>
#include <cmath>

namespace mvx {

TransferFunction TransferFunction::grayscale()
{
    return TransferFunction({{0.0, {0, 0, 0, 0}}, {1.0, {1, 1, 1, 1}}});
}

TransferFunction TransferFunction::opaqueGrayscale()
{
    return TransferFunction({{0.0, {0, 0, 0, 1}}, {1.0, {1, 1, 1, 1}}});
}

TransferFunction TransferFunction::heat(double t)
{
    t = std::clamp(t, 0.0, 0.9);
    const double span = 1.0 - t;
    return TransferFunction({{0.0, {0, 0, 0, 0}},
                             {t, {0, 0, 0, 0}},
                             {t + span * 0.35, {0.8f, 0.05f, 0, 0.5f}},
                             {t + span * 0.7, {1, 0.8f, 0, 0.8f}},
                             {1.0, {1, 1, 1, 1}}});
}

Result<void> TransferFunction::validate() const
{
    if (m_points.empty())
        return makeError(ErrorCode::InvalidArgument, "a transfer function needs at least one point");
    double prev = -1.0;
    for (const auto& p : m_points) {
        if (!(p.position >= 0.0 && p.position <= 1.0))
            return makeError(ErrorCode::InvalidArgument, "transfer function positions must lie within 0..1");
        if (!(p.position > prev))
            return makeError(ErrorCode::InvalidArgument, "transfer function positions must be strictly increasing");
        prev = p.position;
        for (float c : {p.color.x, p.color.y, p.color.z, p.color.w})
            if (!(c >= 0.0f && c <= 1.0f))
                return makeError(ErrorCode::InvalidArgument, "transfer function colour components must lie within 0..1");
    }
    return {};
}

TransferFunction::Lut TransferFunction::bake() const
{
    const TransferFunction fallback = grayscale();
    const auto& pts = validate() ? m_points : fallback.m_points;
    Lut lut{};
    for (int i = 0; i < kLutSize; ++i) {
        const double x = static_cast<double>(i) / (kLutSize - 1);
        Vec4f c;
        if (x <= pts.front().position) {
            c = pts.front().color;
        } else if (x >= pts.back().position) {
            c = pts.back().color;
        } else {
            std::size_t hi = 1;
            while (pts[hi].position < x)
                ++hi;
            const auto& a = pts[hi - 1];
            const auto& b = pts[hi];
            const float t = static_cast<float>((x - a.position) / (b.position - a.position));
            c = {a.color.x + (b.color.x - a.color.x) * t, a.color.y + (b.color.y - a.color.y) * t,
                 a.color.z + (b.color.z - a.color.z) * t, a.color.w + (b.color.w - a.color.w) * t};
        }
        auto q = [](float v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
        lut[static_cast<std::size_t>(i)] = {q(c.x), q(c.y), q(c.z), q(c.w)};
    }
    return lut;
}

} // namespace mvx
