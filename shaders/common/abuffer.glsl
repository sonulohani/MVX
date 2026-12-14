// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// A-buffer (TransparencyMode::ABuffer): per-pixel linked lists of translucent fragments, see ABufferTargets and
// docs/abuffer_oit.md. Fragment shaders only. Bindings 12 and 13 (ABufferTargets::kHeadsBinding / kNodesBinding).
//
// Node layout (uvec4): x = premultiplied rg (half2), y = premultiplied ba (half2),
//                      z = depth (unorm24) << 8 | MSAA coverage mask (8 bits), w = next node (or MVX_AB_EMPTY).
// Two lists per pixel: surfaces (meshes, list 0) and depth-bounded contributors (volumes, CSG results, list 1).
// Contributors read the complete surface list while they append to their own.

#ifndef MVX_ABUFFER_GLSL
#define MVX_ABUFFER_GLSL

#define MVX_AB_EMPTY 0xFFFFFFFFu
#define MVX_AB_SURFACES 0u
#define MVX_AB_RANGED 1u

layout(std430, binding = 12) coherent buffer ABufferHeads {
    uint abCounter;    // nodes requested this frame (may exceed abCapacity: the rest were dropped)
    uint abCapacity;   // nodes in the pool
    uint abWidth;      // view width in pixels
    uint abPixels;     // width * height: the ranged lists start at abHeads[abPixels]
    uint abTruncated;  // pixels whose fragments did not all fit the resolve's sort
    uint abSamples;    // MSAA sample count of the view
    uint abReserved0;
    uint abReserved1;
    uint abHeads[];
};

layout(std430, binding = 13) coherent buffer ABufferNodes {
    uvec4 abNodes[];
};

uint abPixelIndex()
{
    uvec2 p = uvec2(gl_FragCoord.xy);
    return p.y * abWidth + p.x;
}

uint abPackDepth(float depth, uint coverage)
{
    return (uint(clamp(depth, 0.0, 1.0) * 16777215.0 + 0.5) << 8) | (coverage & 0xFFu);
}

float abNodeDepth(uvec4 node)
{
    return float(node.z >> 8) * (1.0 / 16777215.0);
}

vec4 abNodeColor(uvec4 node)
{
    return vec4(unpackHalf2x16(node.x), unpackHalf2x16(node.y));
}

// Appends a premultiplied colour at a depth-buffer depth (gl_FragCoord.z convention) to one of the pixel's lists,
// covering the samples of this fragment.
void abAppend(vec4 premultiplied, float depth, uint list)
{
    if (premultiplied.a <= 0.0 && all(lessThanEqual(premultiplied.rgb, vec3(0.0))))
        return;   // contributes nothing
    uint coverage = abSamples > 1u ? uint(gl_SampleMaskIn[0]) : 1u;
    if (coverage == 0u)
        return;
    uint node = atomicAdd(abCounter, 1u);
    if (node >= abCapacity)
        return;   // the pool is full; counted through abCounter
    uint head = abPixelIndex() + list * abPixels;
    abNodes[node].xyz = uvec3(packHalf2x16(premultiplied.rg), packHalf2x16(premultiplied.ba),
                              abPackDepth(depth, coverage));
    uint next = atomicExchange(abHeads[head], node);
    abNodes[node].w = next;
}

#endif // MVX_ABUFFER_GLSL
