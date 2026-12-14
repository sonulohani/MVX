// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440
#extension GL_GOOGLE_include_directive : require
#define MVX_VOLUME_FRAGMENT
#include "volume_common.glsl"

layout(location = 0) in vec3 vTex;

layout(std140, binding = 0) uniform StreamedVolumeData {
    MVX_VOLUME_COMMON_FIELDS
    vec4 dims0;         // xyz: level-0 voxels, w: brick size
    vec4 cellSize;      // xyz: one page table cell (brick) in texture space, w: brick border
    vec4 atlasInfo;     // xyz: brick atlas size in texels, w: texels per slot edge
    vec4 pageInfo;      // xyz: page table size in cells
} u;

layout(binding = 1) uniform sampler3D atlasTex; // bricks, linear
layout(binding = 2) uniform sampler2D lutTex;
layout(binding = 3) uniform sampler3D pageTex;  // one texel per level-0 brick, nearest: (slot xyz, level + 1)

// The windowed value at a position of the level-0 texture box, or false when no brick is resident there
// (empty, off screen or still loading). The page table names the brick (and its resolution level) that covers
// the position's level-0 cell; the position is then converted to voxels of that level and to the atlas.
bool fetchWindowed(vec3 p, out float w)
{
    ivec3 cells = ivec3(u.pageInfo.xyz);
    ivec3 cell = clamp(ivec3(floor(p / u.cellSize.xyz)), ivec3(0), cells - ivec3(1));
    vec4 e = texelFetch(pageTex, cell, 0);
    int code = int(e.a * 255.0 + 0.5);
    if (code == 0) {
        w = 0.0;
        return false;
    }
    int level = code - 1;
    vec3 slot = floor(e.rgb * 255.0 + 0.5);
    vec3 voxels = p * u.dims0.xyz * exp2(-float(level));        // position in voxels of that level
    vec3 local = voxels - vec3(cell >> level) * u.dims0.w;      // relative to the brick's first voxel
    vec3 texel = slot * u.atlasInfo.w + u.cellSize.w + local;   // inside the slot, past its border
    float s = textureLod(atlasTex, texel / u.atlasInfo.xyz, 0.0).r;
    w = clamp(s * u.encoding.x + u.encoding.y, 0.0, 1.0);
    return true;
}

float windowedOrZero(vec3 p)
{
    float w;
    return fetchWindowed(p, w) ? w : 0.0;
}

// Distance along the ray until it leaves the page table cell around p.
float cellExit(vec3 p, vec3 dir)
{
    vec3 cs = u.cellSize.xyz;
    vec3 c = floor(p / cs);
    vec3 dd = mix(dir, vec3(1e-9), lessThan(abs(dir), vec3(1e-9)));
    vec3 bound = (c + step(0.0, dd)) * cs;
    vec3 t = (bound - p) / dd;
    return max(min(min(t.x, t.y), t.z), 0.0) + 1e-5;
}

vec4 transfer(float w)
{
    return textureLod(lutTex, vec2(w * (255.0 / 256.0) + 0.5 / 256.0, 0.5), 0.0);
}

void main()
{
    Ray ray;
    if (!setupRay(u.ndcToTex, u.viewport.xy, vTex, ray))
        discard;
    int mode = int(u.params.w + 0.5);
    beginRay(u.viewProj * u.texToWorld, u.ndcToTex, u.viewport.xy, ray, mode == 0);
    float opacity = u.params.z;
    vec3 mid = ray.origin + ray.dir * (0.5 * (ray.tMin + ray.tMax));

    if (mode == 2) { // slice
        float denom = dot(u.plane.xyz, ray.dir);
        if (abs(denom) < 1e-9)
            discard;
        float t = (u.plane.w - dot(u.plane.xyz, ray.origin)) / denom;
        if (t < ray.tMin || t > ray.tMax)
            discard;
        float w;
        vec3 p = ray.origin + ray.dir * t;
        if (!fetchWindowed(p, w))
            discard;
        vec4 c = transfer(w);
        float a = clamp(opacity, 0.0, 1.0);
        emitTranslucent(vec4(c.rgb * a, a), u.eyeTex.xyz, u.extentMm.xyz, p);
        return;
    }

    // Samples at the midpoints of n equal cells covering [tMin, tMax] (see volume.frag); cells whose brick is not
    // resident are skipped as a whole.
    float mmPerT = length(ray.dir * u.extentMm.xyz);
    float lengthMm = (ray.tMax - ray.tMin) * mmPerT;
    int n = int(clamp(ceil(lengthMm / u.params.x), 1.0, 4096.0));
    float dt = (ray.tMax - ray.tMin) / float(n);
    float t = ray.tMin + 0.5 * dt;

    if (mode == 1) { // MIP
        float m = 0.0;
        for (int i = 0; i < 4096 && t <= ray.tMax; ++i) {
            vec3 p = ray.origin + ray.dir * t;
            float w;
            if (fetchWindowed(p, w)) {
                m = max(m, w);
                t += dt;
            } else {
                t += max(dt, cellExit(p, ray.dir)); // nothing stored in this brick: skip the whole cell
            }
        }
        vec4 c = transfer(m);
        float a = clamp(c.a * opacity, 0.0, 1.0);
        emitTranslucent(vec4(c.rgb * a, a), u.eyeTex.xyz, u.extentMm.xyz, mid);
        return;
    }

    // DVR, front to back
    float stepRatio = dt * mmPerT / u.params.y;
    vec3 light = normalize(u.lightDir.xyz);
    vec4 acc = vec4(0.0);
    for (int i = 0; i < 4096 && t <= ray.tMax; ++i) {
        cutBefore(acc, ray, t);
        vec3 p = ray.origin + ray.dir * t;
        float w;
        if (!fetchWindowed(p, w)) {
            t += max(dt, cellExit(p, ray.dir));
            continue;
        }
        t += dt;
        vec4 c = transfer(w);
        if (c.a <= 0.0)
            continue;
        float a = 1.0 - pow(1.0 - clamp(c.a * opacity, 0.0, 0.999), stepRatio);
        vec3 col = c.rgb;
        if (u.invDims.w > 0.5) {
            vec3 d = u.invDims.xyz;
            vec3 g = vec3(windowedOrZero(p + vec3(d.x, 0, 0)) - windowedOrZero(p - vec3(d.x, 0, 0)),
                          windowedOrZero(p + vec3(0, d.y, 0)) - windowedOrZero(p - vec3(0, d.y, 0)),
                          windowedOrZero(p + vec3(0, 0, d.z)) - windowedOrZero(p - vec3(0, 0, d.z)));
            vec3 gw = mat3(u.gradToWorld) * g;
            if (dot(gw, gw) > 1e-10)
                col *= 0.35 + 0.65 * abs(dot(normalize(gw), light));
        }
        acc.rgb += (1.0 - acc.a) * col * a;
        acc.a += (1.0 - acc.a) * a;
        if (acc.a > 0.99)
            break;
    }
    emitAccumulated(acc, ray, u.eyeTex.xyz, u.extentMm.xyz, mid);
}
