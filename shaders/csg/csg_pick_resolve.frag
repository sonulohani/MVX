// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 450

// GPU CSG picking, step 2: the surface logic of csg_resolve (sort the crossings, parity per operand, result
// surfaces, surface modes) for the single picked pixel. Instead of shading, the nearest result surface is written
// to a storage buffer: normal and view depth, depth, and which base / tool / kind of surface it is.
// Keep the surface logic in sync with csg_resolve.frag.

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform ViewData {
    mat4 viewProj;
    mat4 view;
    vec4 params;      // x: tolerance abs, y: tolerance rel, z: max layers
    uvec4 dims;       // x: fragments per pixel, y: bases
} v;

layout(std140, binding = 1) uniform Tables {
    vec4 opColor[32];
    uvec4 opInfo[32];     // x: role (0 base, 1 subtract, 2 paint), y: local index, z: flags (1 colour cut, 2 paint inside)
    vec4 baseColor[8];    // a: opacity
    vec4 baseMat[8];
    uvec4 baseInfo[8];    // x: mode (0 front, 1 front and back, 2 all), y: first operand index, z: operand count
    uvec4 baseMasks[8];   // x: subtract mask, y: paint mask (local bits)
} t;

struct Rec {
    float viewDepth;
    float ndcDepth;
    uint normalOct;
    uint info;
};

layout(std430, binding = 2) buffer Counts { uint counts[]; };
layout(std430, binding = 3) readonly buffer Records { Rec records[]; };
layout(std430, binding = 4) buffer Result {
    vec4 normalDepth;     // xyz: normal (result solid, outward), w: view depth
    vec4 ndc;             // x: ndc depth
    uvec4 info;           // x: found, y: kind (1 base, 2 cut face, 3 paint interior), z: base index, w: tool operand + 1
} res;

struct Surf {
    float viewDepth;
    float ndcDepth;
    vec3 normal;
    uint base;
    uint kind;
    uint tool;
};

const int kMaxSurf = 12;
const int kMaxFrag = 64;
const float kOpaque = 0.999;

Rec frags[kMaxFrag];
Surf surfs[kMaxSurf];
int surfCount = 0;

vec3 octDecode(uint packed)
{
    vec2 e = unpackSnorm2x16(packed);
    vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
    if (n.z < 0.0)
        n.xy = (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
    return normalize(n);
}

void addSurface(Surf s)
{
    if (surfCount == kMaxSurf) {
        if (s.viewDepth >= surfs[kMaxSurf - 1].viewDepth)
            return;
        surfCount = kMaxSurf - 1;
    }
    int i = surfCount;
    while (i > 0 && surfs[i - 1].viewDepth > s.viewDepth) {
        surfs[i] = surfs[i - 1];
        --i;
    }
    surfs[i] = s;
    ++surfCount;
}

Surf makeSurface(Rec r, vec3 normal, uint base, uint kind, uint tool)
{
    Surf s;
    s.viewDepth = r.viewDepth;
    s.ndcDepth = r.ndcDepth;
    s.normal = normal;
    s.base = base;
    s.kind = kind;
    s.tool = tool;
    return s;
}

uint highestBit(uint m) { return uint(findMSB(m)); }

void main()
{
    fragColor = vec4(0.0);
    res.info = uvec4(0u);
    uint total = counts[0];
    if (total == 0u)
        return;
    int n = int(min(total, v.dims.x));

    for (int i = 0; i < n; ++i) {
        Rec r = records[uint(i)];
        int j = i;
        while (j > 0 && frags[j - 1].viewDepth > r.viewDepth) {
            frags[j] = frags[j - 1];
            --j;
        }
        frags[j] = r;
    }

    int maxLayers = int(v.params.z);
    for (uint b = 0u; b < v.dims.y; ++b) {
        uint mode = t.baseInfo[b].x;
        uint first = t.baseInfo[b].y;
        uint subMask = t.baseMasks[b].x;
        uint paintMask = t.baseMasks[b].y;
        vec4 bc = t.baseColor[b];
        bool opaqueBase = bc.a >= kOpaque;
        int layers = (mode == 2u && !opaqueBase) ? maxLayers : 1;

        uint inside = 0u;
        int emitted = 0;
        int paintEmitted = 0;
        Surf firstS, lastS;
        int i = 0;
        while (i < n) {
            if (((frags[i].info >> 8) & 0xFFu) != b) {
                ++i;
                continue;
            }
            float d0 = frags[i].viewDepth;
            float tol = max(v.params.x, v.params.y * d0);
            uint before = inside;
            int baseFrag = -1, subFrag = -1;
            int k = i;
            for (; k < n; ++k) {
                if (frags[k].viewDepth - d0 > tol)
                    break;
                if (((frags[k].info >> 8) & 0xFFu) != b)
                    continue;
                uint op = frags[k].info & 0xFFu;
                uint local = t.opInfo[op].y;
                inside ^= 1u << local;
                if (local == 0u && baseFrag < 0)
                    baseFrag = k;
                else if ((subMask & (1u << local)) != 0u && subFrag < 0)
                    subFrag = k;
            }

            bool rBefore = (before & 1u) != 0u && (before & subMask) == 0u;
            bool rAfter = (inside & 1u) != 0u && (inside & subMask) == 0u;
            if (rBefore != rAfter) {
                Surf s;
                if (baseFrag >= 0) {
                    uint paints = inside & paintMask;
                    uint tool = paints != 0u ? first + highestBit(paints) + 1u : 0u;
                    s = makeSurface(frags[baseFrag], octDecode(frags[baseFrag].normalOct), b, 1u, tool);
                } else {
                    uint op = frags[subFrag].info & 0xFFu;
                    s = makeSurface(frags[subFrag], -octDecode(frags[subFrag].normalOct), b, 2u, op + 1u);
                }
                if (emitted == 0)
                    firstS = s;
                lastS = s;
                if (mode == 2u && !opaqueBase && emitted < layers)
                    addSurface(s);
                ++emitted;
            }

            if (rAfter) {
                for (int q = i; q < k; ++q) {
                    if (((frags[q].info >> 8) & 0xFFu) != b)
                        continue;
                    uint op = frags[q].info & 0xFFu;
                    if (t.opInfo[op].x == 2u && (t.opInfo[op].z & 2u) != 0u && paintEmitted < maxLayers) {
                        addSurface(makeSurface(frags[q], octDecode(frags[q].normalOct), b, 3u, op + 1u));
                        ++paintEmitted;
                    }
                }
            }
            i = k;
        }

        if (emitted > 0) {
            if (mode != 2u || opaqueBase) {
                addSurface(firstS);
                if (mode == 1u && !opaqueBase && emitted > 1)
                    addSurface(lastS);
            }
        }
    }

    if (surfCount == 0)
        return;
    res.normalDepth = vec4(surfs[0].normal, surfs[0].viewDepth);
    res.ndc = vec4(surfs[0].ndcDepth, 0.0, 0.0, 0.0);
    res.info = uvec4(1u, surfs[0].kind, surfs[0].base, surfs[0].tool);
}
