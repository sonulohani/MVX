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

layout(std140, binding = 0) uniform VolumeData {
    MVX_VOLUME_COMMON_FIELDS
} u;

layout(binding = 1) uniform sampler3D volumeTex;
layout(binding = 2) uniform sampler2D lutTex;

float windowed(vec3 p)
{
    float s = textureLod(volumeTex, p, 0.0).r;
    return clamp(s * u.encoding.x + u.encoding.y, 0.0, 1.0);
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
        vec4 c = transfer(windowed(ray.origin + ray.dir * t));
        float a = clamp(opacity, 0.0, 1.0);
        emitTranslucent(vec4(c.rgb * a, a), u.eyeTex.xyz, u.extentMm.xyz, ray.origin + ray.dir * t);
        return;
    }

    // N samples at the midpoints of N equal cells covering exactly [tMin, tMax]: the result does not depend on where
    // the interval was cut (depth-peeling slabs) and is exact for a uniform volume.
    float mmPerT = length(ray.dir * u.extentMm.xyz);
    float lengthMm = (ray.tMax - ray.tMin) * mmPerT;
    int n = int(clamp(ceil(lengthMm / u.params.x), 1.0, 4096.0));
    float dt = (ray.tMax - ray.tMin) / float(n);

    if (mode == 1) { // MIP
        float m = 0.0;
        for (int i = 0; i < n; ++i)
            m = max(m, windowed(ray.origin + ray.dir * (ray.tMin + (float(i) + 0.5) * dt)));
        vec4 c = transfer(m);
        float a = clamp(c.a * opacity, 0.0, 1.0);
        emitTranslucent(vec4(c.rgb * a, a), u.eyeTex.xyz, u.extentMm.xyz, mid);
        return;
    }

    // DVR, front to back
    float stepRatio = dt * mmPerT / u.params.y;
    vec3 light = normalize(u.lightDir.xyz);
    vec4 acc = vec4(0.0);
    for (int i = 0; i < n; ++i) {
        float t = ray.tMin + (float(i) + 0.5) * dt;
        cutBefore(acc, ray, t);
        vec3 p = ray.origin + ray.dir * t;
        float w = windowed(p);
        vec4 c = transfer(w);
        if (c.a <= 0.0)
            continue;
        float a = 1.0 - pow(1.0 - clamp(c.a * opacity, 0.0, 0.999), stepRatio);
        vec3 col = c.rgb;
        if (u.invDims.w > 0.5) {
            vec3 d = u.invDims.xyz;
            vec3 g = vec3(windowed(p + vec3(d.x, 0, 0)) - windowed(p - vec3(d.x, 0, 0)),
                          windowed(p + vec3(0, d.y, 0)) - windowed(p - vec3(0, d.y, 0)),
                          windowed(p + vec3(0, 0, d.z)) - windowed(p - vec3(0, 0, d.z)));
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
