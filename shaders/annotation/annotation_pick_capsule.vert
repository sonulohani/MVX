// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

// Picking of round-capped segments: the screen distance from the picked pixel to the segment is evaluated as
// annotation_capsule.vert places it; an instance within the tolerance covers the 1x1 viewport, its depth being
// that distance, so the closest one wins (ties: the one drawn last, as on screen).

layout(location = 0) in vec4 p0w;    // xyz: start, w: width (px)
layout(location = 1) in vec4 p1o;    // xyz: end, w: outline (px)
layout(location = 2) in vec4 off;    // xy: start pixel offset, zw: end pixel offset

layout(std140, binding = 0) uniform AnnotationPickData {
    mat4 viewProj;      // capsules: the item's; surfaces: cropped to the picked pixel
    vec4 viewport;      // xy: size in px, zw: centre of the picked pixel (px)
    vec4 anchorScale;   // xyz: anchor, w: scale applied to the local coordinates
    vec4 params;        // x: tolerance (px), y: 1 = indexed surface
} u;

layout(location = 0) out vec3 vWorld;
layout(location = 1) flat out uint vPrimitive;
layout(location = 2) flat out uint vKind;
layout(location = 3) flat out float vDistance;

void main()
{
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
    vWorld = vec3(0.0);
    vPrimitive = uint(gl_InstanceIndex);
    vKind = 0u;
    vDistance = 0.0;

    vec3 l0 = u.anchorScale.xyz + p0w.xyz * u.anchorScale.w;
    vec3 l1 = u.anchorScale.xyz + p1o.xyz * u.anchorScale.w;
    vec4 c0 = u.viewProj * vec4(l0, 1.0);
    vec4 c1 = u.viewProj * vec4(l1, 1.0);
    const float e = 1e-4;
    if (c0.w < e && c1.w < e)
        return;
    if (c0.w < e) {
        float s = (e - c0.w) / (c1.w - c0.w);
        c0 = mix(c0, c1, s);
        l0 = mix(l0, l1, s);
    } else if (c1.w < e) {
        float s = (e - c1.w) / (c0.w - c1.w);
        c1 = mix(c1, c0, s);
        l1 = mix(l1, l0, s);
    }

    vec2 vp = u.viewport.xy;
    vec2 a = (c0.xy / c0.w * 0.5 + 0.5) * vp + off.xy;
    vec2 b = (c1.xy / c1.w * 0.5 + 0.5) * vp + off.zw;
    vec2 ab = b - a;
    float l2 = dot(ab, ab);
    float h = l2 > 1e-8 ? clamp(dot(u.viewport.zw - a, ab) / l2, 0.0, 1.0) : 0.0;
    float d = max(length(u.viewport.zw - (a + ab * h)) - p0w.w * 0.5, 0.0);
    if (d > u.params.x)
        return;

    // the screen parameter h as a parameter of the 3D segment (perspective)
    float k = h * c0.w / (h * c0.w + (1.0 - h) * c1.w);
    vWorld = mix(l0, l1, k);
    vDistance = d;
    vec2 corner = vec2(gl_VertexIndex == 1 ? 3.0 : -1.0, gl_VertexIndex == 2 ? 3.0 : -1.0);
    gl_Position = vec4(corner, 0.999 * d / (u.params.x + 1.0), 1.0);
}
