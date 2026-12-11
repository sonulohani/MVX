// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec3 vTex;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform StreamedVolumeData {
    mat4 viewProj;
    mat4 texToWorld;
    mat4 gradToWorld;
    vec4 eyeTex;
    vec4 lightDir;
    vec4 encoding;
    vec4 params;
    vec4 extentMm;
    vec4 invDims;
    vec4 plane;
    vec4 dims0;
    vec4 cellSize;
    vec4 atlasInfo;
    vec4 pageInfo;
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

bool intersectBox(vec3 o, vec3 d, out float t0, out float t1)
{
    vec3 dd = mix(d, vec3(1e-9), lessThan(abs(d), vec3(1e-9)));
    vec3 inv = 1.0 / dd;
    vec3 a = (vec3(0.0) - o) * inv, b = (vec3(1.0) - o) * inv;
    vec3 tmin = min(a, b), tmax = max(a, b);
    t0 = max(max(tmin.x, tmin.y), tmin.z);
    t1 = min(min(tmax.x, tmax.y), tmax.z);
    return t1 > max(t0, 0.0);
}

void main()
{
    vec3 eye = u.eyeTex.xyz;
    vec3 dir = normalize(vTex - eye);
    float t0, t1;
    if (!intersectBox(eye, dir, t0, t1))
        discard;
    bool inside = u.eyeTex.w > 0.5;
    // Only the face where the ray enters draws (the far faces would draw it twice).
    if (!inside && dot(vTex - eye, dir) > t0 + 1e-3)
        discard;
    float tStart = max(t0, 0.0);
    int mode = int(u.params.w + 0.5);
    float opacity = u.params.z;

    if (mode == 2) { // slice
        float denom = dot(u.plane.xyz, dir);
        if (abs(denom) < 1e-9)
            discard;
        float t = (u.plane.w - dot(u.plane.xyz, eye)) / denom;
        if (t < tStart || t > t1)
            discard;
        float w;
        if (!fetchWindowed(eye + dir * t, w))
            discard;
        vec4 c = transfer(w);
        float a = clamp(opacity, 0.0, 1.0);
        fragColor = vec4(c.rgb * a, a);
        return;
    }

    float mmPerT = length(dir * u.extentMm.xyz);
    float ds = u.params.x / mmPerT;
    if (mode == 1) { // MIP
        float m = 0.0;
        float t = tStart;
        for (int i = 0; i < 4096 && t <= t1; ++i) {
            vec3 p = eye + dir * t;
            float w;
            if (fetchWindowed(p, w)) {
                m = max(m, w);
                t += ds;
            } else {
                t += max(ds, cellExit(p, dir)); // nothing stored in this brick: skip the whole cell
            }
        }
        vec4 c = transfer(m);
        float a = clamp(c.a * opacity, 0.0, 1.0);
        fragColor = vec4(c.rgb * a, a);
        return;
    }

    // DVR, front to back
    float stepRatio = u.params.x / u.params.y;
    vec3 light = normalize(u.lightDir.xyz);
    vec4 acc = vec4(0.0);
    float t = tStart;
    for (int i = 0; i < 4096 && t <= t1; ++i) {
        vec3 p = eye + dir * t;
        float w;
        if (!fetchWindowed(p, w)) {
            t += max(ds, cellExit(p, dir));
            continue;
        }
        t += ds;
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
    fragColor = acc;
}
