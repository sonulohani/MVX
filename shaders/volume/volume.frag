// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec3 vTex;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform VolumeData {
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
        vec4 c = transfer(windowed(eye + dir * t));
        float a = clamp(opacity, 0.0, 1.0);
        fragColor = vec4(c.rgb * a, a);
        return;
    }

    float mmPerT = length(dir * u.extentMm.xyz);
    float ds = u.params.x / mmPerT;
    if (mode == 1) { // MIP
        float m = 0.0;
        float t = tStart;
        for (int i = 0; i < 4096 && t <= t1; ++i, t += ds)
            m = max(m, windowed(eye + dir * t));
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
    for (int i = 0; i < 4096 && t <= t1; ++i, t += ds) {
        vec3 p = eye + dir * t;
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
    fragColor = acc;
}
