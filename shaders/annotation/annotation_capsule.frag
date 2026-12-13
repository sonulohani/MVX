// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec2 vPos;
layout(location = 2) flat in vec4 vSeg;
layout(location = 3) flat in vec4 vParams;
layout(location = 0) out vec4 fragColor;

float coverage(float signedDistance)
{
    return clamp(0.5 - signedDistance, 0.0, 1.0);
}

void main()
{
    vec2 a = vSeg.xy, b = vSeg.zw;
    vec2 ab = b - a;
    float l2 = dot(ab, ab);
    float h = l2 > 1e-8 ? clamp(dot(vPos - a, ab) / l2, 0.0, 1.0) : 0.0;
    float d = length(vPos - (a + ab * h)) - vParams.x;

    float alpha = coverage(d);
    float outline = vParams.y;
    if (outline > 0.0)
        alpha *= 1.0 - coverage(d + outline);
    float period = vParams.z;
    if (period > 0.0 && l2 > 1e-8) {
        float along = dot(vPos - a, ab) * inversesqrt(l2);
        float ph = fract(along / period);
        alpha *= clamp((0.5 - ph) * period + 0.5, 0.0, 1.0) * clamp(ph * period + 0.5, 0.0, 1.0);
    }
    if (alpha <= 0.003)
        discard;
    fragColor = vec4(vColor.rgb, vColor.a * alpha);
}
