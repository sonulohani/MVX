// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 450

// GPU CSG picking, step 1: append (view depth, depth, normal, operand) to the picked pixel's record list.
// Unlike csg_collect there is no depth test: ordinary meshes are compared on the CPU afterwards.

layout(location = 0) in vec3 vNormal;
layout(location = 1) in float vViewDepth;
layout(location = 2) flat in uint vInfo;

layout(std140, binding = 0) uniform ViewData {
    mat4 viewProj;
    mat4 view;
    vec4 params;
    uvec4 dims;       // x: fragments per pixel, y: bases
} v;

struct Rec {
    float viewDepth;
    float ndcDepth;
    uint normalOct;
    uint info;       // operand global index | base index << 8
};

layout(std430, binding = 2) buffer Counts { uint counts[]; };
layout(std430, binding = 3) buffer Records { Rec records[]; };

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
    uint slot = atomicAdd(counts[0], 1u);
    if (slot >= v.dims.x)
        return;
    Rec r;
    r.viewDepth = vViewDepth;
    r.ndcDepth = gl_FragCoord.z;
    r.normalOct = packSnorm2x16(octEncode(normalize(vNormal)));
    r.info = vInfo;
    records[slot] = r;
}
