// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec3 p0;
layout(location = 1) in vec3 p1;
layout(location = 2) in vec4 color;
layout(location = 0) out vec4 vColor;

layout(std140, binding = 0) uniform LineData {
    mat4 viewProj;
    vec4 params; // x: width (pixels), y: viewport width, z: viewport height
} u;

const float endSel[6] = float[6](0.0, 0.0, 1.0, 1.0, 0.0, 1.0);
const float sideSel[6] = float[6](-1.0, 1.0, -1.0, -1.0, 1.0, 1.0);

void main()
{
    vec4 c0 = u.viewProj * vec4(p0, 1.0);
    vec4 c1 = u.viewProj * vec4(p1, 1.0);
    vec2 viewport = u.params.yz;
    vec2 s0 = c0.xy / c0.w, s1 = c1.xy / c1.w;
    vec2 dirPx = (s1 - s0) * viewport * 0.5;
    float len = length(dirPx);
    dirPx = len > 1e-6 ? dirPx / len : vec2(1.0, 0.0);
    vec2 normalPx = vec2(-dirPx.y, dirPx.x);
    int i = gl_VertexIndex;
    vec2 ndc = mix(s0, s1, endSel[i]) + normalPx * sideSel[i] * u.params.x / viewport;
    gl_Position = vec4(ndc, 0.0, 1.0);
    vColor = color;
}
