// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/annotation/Colormap.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <vector>

namespace mvx {

namespace {

struct Stop {
    float t;
    float r, g, b;
};

Vec4f ramp(std::initializer_list<Stop> stops, float t)
{
    const Stop* s = stops.begin();
    const std::size_t n = stops.size();
    if (t <= s[0].t)
        return {s[0].r, s[0].g, s[0].b, 1.f};
    for (std::size_t i = 1; i < n; ++i)
        if (t <= s[i].t) {
            const float u = (t - s[i - 1].t) / (s[i].t - s[i - 1].t);
            return {s[i - 1].r + (s[i].r - s[i - 1].r) * u, s[i - 1].g + (s[i].g - s[i - 1].g) * u,
                    s[i - 1].b + (s[i].b - s[i - 1].b) * u, 1.f};
        }
    return {s[n - 1].r, s[n - 1].g, s[n - 1].b, 1.f};
}

} // namespace

Vec4f colormapColor(Colormap map, float t)
{
    if (std::isnan(t))
        return {0.5f, 0.5f, 0.5f, 1.f};
    t = std::clamp(t, 0.f, 1.f);
    switch (map) {
    case Colormap::Jet:
        return ramp({{0.f, 0.f, 0.f, 0.55f}, {0.125f, 0.f, 0.f, 1.f}, {0.375f, 0.f, 0.9f, 1.f}, {0.5f, 0.2f, 1.f, 0.2f},
                     {0.625f, 1.f, 1.f, 0.f}, {0.875f, 1.f, 0.1f, 0.f}, {1.f, 0.55f, 0.f, 0.f}}, t);
    case Colormap::Viridis:
        return ramp({{0.f, 0.267f, 0.005f, 0.329f}, {0.25f, 0.230f, 0.322f, 0.546f}, {0.5f, 0.128f, 0.567f, 0.551f},
                     {0.75f, 0.369f, 0.789f, 0.383f}, {1.f, 0.993f, 0.906f, 0.144f}}, t);
    case Colormap::Turbo:
        return ramp({{0.f, 0.19f, 0.07f, 0.23f}, {0.15f, 0.27f, 0.41f, 0.93f}, {0.3f, 0.11f, 0.78f, 0.93f},
                     {0.45f, 0.2f, 0.95f, 0.4f}, {0.6f, 0.7f, 0.98f, 0.15f}, {0.75f, 0.98f, 0.73f, 0.1f},
                     {0.9f, 0.85f, 0.25f, 0.05f}, {1.f, 0.48f, 0.02f, 0.01f}}, t);
    case Colormap::CoolWarm:
        return ramp({{0.f, 0.230f, 0.299f, 0.754f}, {0.5f, 0.865f, 0.865f, 0.865f}, {1.f, 0.706f, 0.016f, 0.150f}}, t);
    case Colormap::Heat:
        return ramp({{0.f, 0.f, 0.f, 0.f}, {0.4f, 0.9f, 0.1f, 0.f}, {0.75f, 1.f, 0.85f, 0.1f}, {1.f, 1.f, 1.f, 0.9f}}, t);
    case Colormap::Grayscale:
        break;
    }
    return {t, t, t, 1.f};
}

} // namespace mvx
