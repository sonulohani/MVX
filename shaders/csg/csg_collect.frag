// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 450

// GPU CSG, step 1: append (view depth, depth, normal, operand) to the pixel's record list.
// early_fragment_tests: fragments hidden by ordinary opaque geometry never write.
layout(early_fragment_tests) in;

layout(location = 0) in vec3 vNormal;
layout(location = 1) in float vViewDepth;
layout(location = 2) flat in uint vInfo;

layout(std140, binding = 0) uniform ViewData {
    mat4 viewProj;
    mat4 view;
    mat4 invViewProj;
    vec4 eye;
    vec4 lightDir;
    vec4 lightColor;
    uvec4 dims;
    vec4 params;
} v;

struct Rec {
    float viewDepth;
    float ndcDepth;
    uint normalOct;
    uint info;       // operand global index | base index << 8
};

layout(std430, binding = 2) buffer Counts { uint counts[]; };
layout(std430, binding = 3) buffer Records { Rec records[]; };
layout(std430, binding = 4) buffer Stats { uint stats[]; };  // 0: dropped fragments, 1: overflowing pixels, 2: truncated pixels

vec2 octEncode(vec3 n)
{
    n /= (abs(n.x) + abs(n.y) + abs(n.z));
    vec2 e = n.xy;
    if (n.z < 0.0)
        e = (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
    return e;
}

void main()
{
    uvec2 px = uvec2(gl_FragCoord.xy);
    uint pixel = px.y * v.dims.x + px.x;
    uint slot = atomicAdd(counts[pixel], 1u);
    if (slot >= v.dims.z) {
        atomicAdd(stats[0], 1u);
        return;
    }
    vec3 n = normalize(vNormal);
    Rec r;
    r.viewDepth = vViewDepth;
    r.ndcDepth = gl_FragCoord.z;
    r.normalOct = packSnorm2x16(octEncode(n));
    r.info = vInfo;
    records[pixel * v.dims.z + slot] = r;
}
