// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

// One instance = one round-capped segment of constant pixel width (zero length: a disc). The quad is built in
// pixel space around the projected end points; the fragment shader evaluates the exact signed distance.

layout(location = 0) in vec4 p0w;    // xyz: start, w: width (px)
layout(location = 1) in vec4 p1o;    // xyz: end, w: outline (px, 0 = filled)
layout(location = 2) in vec4 off;    // xy: start pixel offset, zw: end pixel offset
layout(location = 3) in vec4 color;  // straight alpha
layout(location = 4) in float dash;  // dash period in px, 0 = solid

layout(std140, binding = 0) uniform AnnotationData {
    mat4 viewProj;
    vec4 viewport;      // xy: size in px, z: 1 = write the real depth (depth tested), 0 = z = 0
    vec4 anchorScale;   // xyz: anchor, w: scale applied to the local coordinates
    vec4 light;         // unused here
} u;

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vPos;                 // pixel position
layout(location = 2) flat out vec4 vSeg;            // start.xy, end.xy (px)
layout(location = 3) flat out vec4 vParams;         // half width, outline, dash, unused

const float kAa = 1.0;
const float endSel[6] = float[6](0.0, 0.0, 1.0, 1.0, 0.0, 1.0);
const float sideSel[6] = float[6](-1.0, 1.0, -1.0, -1.0, 1.0, 1.0);

void main()
{
    vec4 c0 = u.viewProj * vec4(u.anchorScale.xyz + p0w.xyz * u.anchorScale.w, 1.0);
    vec4 c1 = u.viewProj * vec4(u.anchorScale.xyz + p1o.xyz * u.anchorScale.w, 1.0);

    // clip the segment to the near side of the eye plane
    const float e = 1e-4;
    if (c0.w < e && c1.w < e) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        vColor = vec4(0.0); vPos = vec2(0.0); vSeg = vec4(0.0); vParams = vec4(0.0);
        return;
    }
    if (c0.w < e)
        c0 = mix(c0, c1, (e - c0.w) / (c1.w - c0.w));
    else if (c1.w < e)
        c1 = mix(c1, c0, (e - c1.w) / (c0.w - c1.w));

    vec2 vp = u.viewport.xy;
    vec3 n0 = c0.xyz / c0.w, n1 = c1.xyz / c1.w;
    vec2 a = (n0.xy * 0.5 + 0.5) * vp + off.xy;
    vec2 b = (n1.xy * 0.5 + 0.5) * vp + off.zw;

    vec2 d = b - a;
    float len = length(d);
    vec2 dir = len > 1e-4 ? d / len : vec2(1.0, 0.0);
    vec2 nrm = vec2(-dir.y, dir.x);
    float hw = p0w.w * 0.5;
    float reach = hw + kAa;

    int i = gl_VertexIndex;
    float es = endSel[i];
    vec2 base = mix(a, b, es);
    vec2 pos = base + dir * (es > 0.5 ? reach : -reach) + nrm * sideSel[i] * reach;

    vec2 ndc = pos / vp * 2.0 - 1.0;
    float z = u.viewport.z > 0.5 ? max(mix(n0.z, n1.z, es) - 2e-4, 0.0) : 0.0;
    gl_Position = vec4(ndc, z, 1.0);
    vColor = color;
    vPos = pos;
    vSeg = vec4(a, b);
    vParams = vec4(hw, p1o.w, dash, 0.0);
}
