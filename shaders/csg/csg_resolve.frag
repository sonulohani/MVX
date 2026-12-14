// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 450
#extension GL_GOOGLE_include_directive : require

// GPU CSG, step 2: per pixel, sort the crossings by depth, track membership per operand by parity, emit a
// result surface whenever membership in the remaining solid changes, apply the base's surface mode, drop
// everything behind the first opaque surface and composite the rest back to front.

#ifdef MVX_ABUFFER
// A-buffer (translucent resolve only): every surface of the stack is appended at its own depth to the
// contributor list, so the resolve interleaves it exactly with meshes and volume pieces. No colour output.
#include "abuffer.glsl"
#endif

#ifdef MVX_OIT
// Weighted blended OIT (docs/unified_transparency.md): the stack is one fragment at its nearest surface.
layout(location = 0) out vec4 accumColor;
layout(location = 1) out vec4 coverage;
#else
layout(location = 0) out vec4 fragColor;
#endif

layout(std140, binding = 0) uniform ViewData {
    mat4 viewProj;
    mat4 view;
    mat4 invViewProj;
    vec4 eye;
    vec4 lightDir;
    vec4 lightColor;
    uvec4 dims;   // x: width, y: height, z: fragments per pixel, w: bases
    vec4 params;  // x: tolerance abs, y: tolerance rel, z: max layers, w: pass (0 opaque, 1 translucent and last, 2 translucent)
} v;

layout(std140, binding = 1) uniform Tables {
    vec4 opColor[32];     // rgb: diffuse colour
    uvec4 opInfo[32];     // x: role (0 base, 1 subtract, 2 paint), y: local index, z: flags (1 colour cut, 2 paint inside)
    vec4 baseColor[8];    // rgb, a: opacity
    vec4 baseMat[8];      // ambient, diffuse, specular, shininess
    uvec4 baseInfo[8];    // x: mode (0 front, 1 front and back, 2 all), y: first operand index, z: operand count
    uvec4 baseMasks[8];   // x: subtract mask, y: paint mask (local bits)
} t;

// Depth interval of this draw (translucent passes): see TranslucentRange in Renderer.hpp.
layout(binding = 5) uniform sampler2D opaqueDepthTex;  // R32F copy of the opaque depth (1 = nothing)
layout(binding = 6) uniform sampler2D nearDepthTex;    // exclusive lower bound (depth-peeling slabs)
layout(binding = 7) uniform sampler2D farDepthTex;     // exclusive upper bound
layout(std140, binding = 8) uniform SlabData {
    vec4 bounds;  // x: 1 when nearDepthTex bounds the stack, y: 1 when farDepthTex does
} slab;

struct Rec {
    float viewDepth;
    float ndcDepth;
    uint normalOct;
    uint info;
};

layout(std430, binding = 2) buffer Counts { uint counts[]; };
layout(std430, binding = 3) readonly buffer Records { Rec records[]; };
layout(std430, binding = 4) buffer Stats { uint stats[]; };

struct Surf {
    float viewDepth;
    float ndcDepth;
    vec3 normal;
    vec3 color;
    uint base;
    float alpha;
};

const int kMaxSurf = 12;
const int kMaxFrag = 64;
const float kOpaque = 0.999;

Rec frags[kMaxFrag];
Surf surfs[kMaxSurf];
int surfCount = 0;
bool truncated = false;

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
        truncated = true;
        if (s.viewDepth >= surfs[kMaxSurf - 1].viewDepth)
            return;
        surfCount = kMaxSurf - 1;  // drop the farthest
    }
    int i = surfCount;
    while (i > 0 && surfs[i - 1].viewDepth > s.viewDepth) {
        surfs[i] = surfs[i - 1];
        --i;
    }
    surfs[i] = s;
    ++surfCount;
}

Surf makeSurface(Rec r, vec3 normal, vec3 color, uint base, float alpha)
{
    Surf s;
    s.viewDepth = r.viewDepth;
    s.ndcDepth = r.ndcDepth;
    s.normal = normal;
    s.color = color;
    s.base = base;
    s.alpha = alpha;
    return s;
}

uint highestBit(uint m) { return uint(findMSB(m)); }

vec4 shade(Surf s, vec2 ndcXY)
{
    vec4 wp = v.invViewProj * vec4(ndcXY, s.ndcDepth, 1.0);
    vec3 pos = wp.xyz / wp.w;
    vec3 vdir = normalize(v.eye.xyz - pos);
    vec3 n = s.normal;
    if (dot(n, vdir) < 0.0)
        n = -n;  // two-sided
    vec3 l = normalize(v.lightDir.xyz);
    vec3 h = normalize(l + vdir);
    vec4 m = t.baseMat[s.base];
    float diff = m.y * max(dot(n, l), 0.0);
    float spec = m.z * pow(max(dot(n, h), 0.0), max(m.w, 1.0)) * step(0.0, dot(n, l));
    vec3 lit = s.color * (m.x + diff) * v.lightColor.rgb + vec3(spec) * v.lightColor.rgb;
    return vec4(lit, s.alpha);
}

void main()
{
    uvec2 px = uvec2(gl_FragCoord.xy);
    uint pixel = px.y * v.dims.x + px.x;
    uint total = counts[pixel];
    bool translucentPass = v.params.w > 0.5;
    bool lastDraw = v.params.w > 0.5 && v.params.w < 1.5;   // the frame's final translucent draw recycles the storage
    if (total == 0u)
        discard;
    if (lastDraw) {
        counts[pixel] = 0u;  // consumed: the next frame starts empty
        if (total > v.dims.z)
            atomicAdd(stats[1], 1u);
    }
    int n = int(min(total, v.dims.z));

    // load and sort by view depth
    for (int i = 0; i < n; ++i) {
        Rec r = records[pixel * v.dims.z + uint(i)];
        int j = i;
        while (j > 0 && frags[j - 1].viewDepth > r.viewDepth) {
            frags[j] = frags[j - 1];
            --j;
        }
        frags[j] = r;
    }

    int maxLayers = int(v.params.z);
    for (uint b = 0u; b < v.dims.w; ++b) {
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
                    vec3 c = bc.rgb;
                    uint paints = inside & paintMask;
                    if (paints != 0u)
                        c = t.opColor[first + highestBit(paints)].rgb;
                    s = makeSurface(frags[baseFrag], octDecode(frags[baseFrag].normalOct), c, b, bc.a);
                } else {
                    uint op = frags[subFrag].info & 0xFFu;
                    vec3 c = (t.opInfo[op].z & 1u) != 0u ? t.opColor[op].rgb : bc.rgb;
                    s = makeSurface(frags[subFrag], -octDecode(frags[subFrag].normalOct), c, b, bc.a);
                }
                if (emitted == 0)
                    firstS = s;
                lastS = s;
                if (mode == 2u && !opaqueBase && emitted < layers)
                    addSurface(s);
                ++emitted;
            }

            // interior surfaces of paint tools that lie inside the remaining solid: translucent, ALL mode
            if (rAfter) {
                for (int q = i; q < k; ++q) {
                    if (((frags[q].info >> 8) & 0xFFu) != b)
                        continue;
                    uint op = frags[q].info & 0xFFu;
                    if (t.opInfo[op].x == 2u && (t.opInfo[op].z & 2u) != 0u && paintEmitted < maxLayers) {
                        addSurface(makeSurface(frags[q], octDecode(frags[q].normalOct), t.opColor[op].rgb, b,
                                               min(bc.a, 0.5)));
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

    if (lastDraw && truncated)
        atomicAdd(stats[2], 1u);
    if (surfCount == 0)
        discard;

    // discard layers occluded by an opaque CSG surface
    int last = surfCount - 1;
    bool anyOpaque = false;
    for (int s = 0; s < surfCount; ++s) {
        if (surfs[s].alpha >= kOpaque) {
            last = s;
            anyOpaque = true;
            break;
        }
    }
    if (anyOpaque == translucentPass)
        discard;

    if (translucentPass) {
        // keep the surfaces inside this draw's depth interval: (near bound, min(far bound, opaque depth))
        ivec2 pxi = ivec2(gl_FragCoord.xy);
        float zFar = texelFetch(opaqueDepthTex, pxi, 0).r;
        if (slab.bounds.y > 0.5)
            zFar = min(zFar, texelFetch(farDepthTex, pxi, 0).r);
        float zNear = slab.bounds.x > 0.5 ? texelFetch(nearDepthTex, pxi, 0).r : -1.0;
        int kept = 0;
        for (int s = 0; s < surfCount; ++s)
            if (surfs[s].ndcDepth > zNear && surfs[s].ndcDepth < zFar)
                surfs[kept++] = surfs[s];
        surfCount = kept;
        if (surfCount == 0)
            discard;
        last = surfCount - 1;
    }

    vec2 ndcXY = gl_FragCoord.xy / vec2(v.dims.xy) * 2.0 - 1.0;
#ifdef MVX_ABUFFER
    for (int s = last; s >= 0; --s) {
        vec4 c = shade(surfs[s], ndcXY);
        abAppend(vec4(c.rgb * c.a, c.a), surfs[s].ndcDepth, MVX_AB_RANGED);
    }
#else
    vec4 acc = vec4(0.0);  // premultiplied, composited back to front
    for (int s = last; s >= 0; --s) {
        vec4 c = shade(surfs[s], ndcXY);
        acc = vec4(c.rgb * c.a, c.a) + acc * (1.0 - c.a);
    }
#ifdef MVX_OIT
    float a = acc.a;
    if (a <= 0.0)
        discard;
    float z = surfs[0].viewDepth;                              // mm
    float w = a * clamp(0.03 / (1e-5 + pow(z / 200.0, 4.0)), 1e-2, 3e3);
    accumColor = vec4(acc.rgb * w, a * w);                     // blended additively
    coverage = vec4(a);                                        // c' = a + c * (1 - a)
#else
    fragColor = acc;
    gl_FragDepth = surfs[0].ndcDepth;  // opaque stacks: the whole stack is depth-tested as one fragment
#endif
#endif // MVX_ABUFFER
}
