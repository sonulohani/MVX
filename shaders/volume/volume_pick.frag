// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440
#extension GL_GOOGLE_include_directive : require

// Which sample of the pixel's ray is picked. The ray and the sampling positions are those of volume.frag and
// streamed_volume.frag (midpoints of equal cells covering the box interval; cells without a resident brick are
// skipped), so the pick agrees with the picture. MVX_STREAMED selects the brick cache.

layout(std140, binding = 0) uniform VolumePickData {
    mat4 ndcToTex;
    vec4 pickNdc;       // xy: the picked pixel's centre in NDC
    vec4 encoding;      // windowed = texel * x + y; physical = texel * z + w
    vec4 params;        // x: step (mm), y: reference step (mm), z: opacity scale, w: mode
    vec4 policy;        // x: policy, y: opacity threshold, z: intensity threshold
    vec4 extentMm;
    vec4 plane;         // slice plane in texture space: dot(xyz, p) = w
    vec4 dims0;         // xyz: voxels, w: brick size
    vec4 cellSize;      // xyz: page table cell in texture space, w: brick border
    vec4 atlasInfo;     // xyz: brick atlas size, w: texels per slot edge
    vec4 pageInfo;      // xyz: page table cells
} u;

layout(binding = 1) uniform sampler3D volumeTex; // the volume, or the brick atlas
layout(binding = 2) uniform sampler2D lutTex;
#ifdef MVX_STREAMED
layout(binding = 3) uniform sampler3D pageTex;
#endif

layout(location = 0) out vec4 outPosition; // texture space position, 1 when something was picked
layout(location = 1) out vec4 outValue;    // x: raw texel of the nearest voxel, y: pyramid level

// The raw texel at p, or false when no data is resident there.
bool fetchTexel(vec3 p, out float s, out int level)
{
#ifdef MVX_STREAMED
    ivec3 cells = ivec3(u.pageInfo.xyz);
    ivec3 cell = clamp(ivec3(floor(p / u.cellSize.xyz)), ivec3(0), cells - ivec3(1));
    vec4 e = texelFetch(pageTex, cell, 0);
    int code = int(e.a * 255.0 + 0.5);
    if (code == 0) {
        s = 0.0;
        level = 0;
        return false;
    }
    level = code - 1;
    vec3 slot = floor(e.rgb * 255.0 + 0.5);
    vec3 voxels = p * u.dims0.xyz * exp2(-float(level));
    vec3 local = voxels - vec3(cell >> level) * u.dims0.w;
    vec3 texel = slot * u.atlasInfo.w + u.cellSize.w + local;
    s = textureLod(volumeTex, texel / u.atlasInfo.xyz, 0.0).r;
#else
    level = 0;
    s = textureLod(volumeTex, p, 0.0).r;
#endif
    return true;
}

// The stored texel of the voxel nearest to p (at the resolution p is resident at).
void report(vec3 p)
{
    float s;
    int level;
    if (!fetchTexel(p, s, level))
        return;
    vec3 scale = u.dims0.xyz * exp2(-float(level));
    vec3 centre = (min(floor(p * scale), ceil(scale) - 1.0) + 0.5) / scale;
    float exact;
    int centreLevel;
    if (fetchTexel(clamp(centre, vec3(0.0), vec3(1.0)), exact, centreLevel))
        s = exact;
    outPosition = vec4(p, 1.0);
    outValue = vec4(s, float(level), 0.0, 0.0);
}

float cellExit(vec3 p, vec3 dir)
{
    vec3 cs = u.cellSize.xyz;
    vec3 c = floor(p / cs);
    vec3 dd = mix(dir, vec3(1e-9), lessThan(abs(dir), vec3(1e-9)));
    vec3 bound = (c + step(0.0, dd)) * cs;
    vec3 t = (bound - p) / dd;
    return max(min(min(t.x, t.y), t.z), 0.0) + 1e-5;
}

vec3 unproject(float depth)
{
    vec4 h = u.ndcToTex * vec4(u.pickNdc.xy, depth, 1.0);
    return h.xyz / h.w;
}

void main()
{
    outPosition = vec4(0.0);
    outValue = vec4(0.0);

    vec3 origin = unproject(0.0);
    vec3 dir = normalize(unproject(1.0) - origin);
    vec3 dd = mix(dir, vec3(1e-9), lessThan(abs(dir), vec3(1e-9)));
    vec3 a = (vec3(0.0) - origin) / dd, b = (vec3(1.0) - origin) / dd;
    vec3 lo = min(a, b), hi = max(a, b);
    float tMin = max(max(max(lo.x, lo.y), lo.z), 0.0);
    float tMax = min(min(hi.x, hi.y), hi.z);
    if (tMax <= tMin)
        return;

    int mode = int(u.params.w + 0.5);
    float opacity = u.params.z;
    if (mode == 2) { // slice
        float denom = dot(u.plane.xyz, dir);
        if (abs(denom) < 1e-9 || opacity <= 0.0)
            return;
        float t = (u.plane.w - dot(u.plane.xyz, origin)) / denom;
        if (t >= tMin && t <= tMax)
            report(origin + dir * t);
        return;
    }

    float mmPerT = length(dir * u.extentMm.xyz);
    int n = int(clamp(ceil((tMax - tMin) * mmPerT / u.params.x), 1.0, 4096.0));
    float dt = (tMax - tMin) / float(n);
    float stepRatio = dt * mmPerT / u.params.y;
    int policy = int(u.policy.x + 0.5); // VolumePickPolicy
    float accumulated = 0.0;
    float best = -3.402823e38;
    vec3 bestAt = vec3(0.0);
    bool found = false;
    float t = tMin + 0.5 * dt;
    for (int i = 0; i < 4096 && t <= tMax; ++i) {
        vec3 p = origin + dir * t;
        float s;
        int level;
        if (!fetchTexel(p, s, level)) {
            t += max(dt, cellExit(p, dir));
            continue;
        }
        t += dt;
        float value = s * u.encoding.z + u.encoding.w;
        if (policy == 3) {          // IntensityThreshold
            if (value >= u.policy.z) {
                report(p);
                return;
            }
            continue;
        }
        if (policy == 4) {          // MaxIntensity
            if (value > best) {
                best = value;
                bestAt = p;
                found = true;
            }
            continue;
        }
        float w = clamp(s * u.encoding.x + u.encoding.y, 0.0, 1.0);
        float c = textureLod(lutTex, vec2(w * (255.0 / 256.0) + 0.5 / 256.0, 0.5), 0.0).a;
        if (c <= 0.0 || opacity <= 0.0)
            continue;
        if (policy == 1) {          // FirstVisible
            report(p);
            return;
        }
        float alpha = 1.0 - pow(1.0 - clamp(c * opacity, 0.0, 0.999), stepRatio);
        accumulated += (1.0 - accumulated) * alpha;
        if (accumulated >= u.policy.y) {
            report(p);
            return;
        }
    }
    if (found)
        report(bestAt);
}
