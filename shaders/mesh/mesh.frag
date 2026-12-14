// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vWorldPos;

#ifdef MVX_ABUFFER
// A-buffer: the fragment is appended to the pixel's surface list (no colour output). Early depth testing keeps
// fragments hidden by opaque geometry out of the list.
layout(early_fragment_tests) in;
#include "abuffer.glsl"
#elif defined(MVX_OIT)
// Weighted blended order-independent transparency: accumulation and coverage targets.
layout(location = 0) out vec4 accumColor;
layout(location = 1) out vec4 coverage;
#else
layout(location = 0) out vec4 fragColor;
#endif

#ifdef MVX_PEEL
// Depth peeling layer: premultiplied colour; fragments at or behind the opaque depth and
// (for layers after the first) at or in front of the previous layer's depth are rejected.
layout(binding = 2) uniform sampler2D prevDepthTex;
layout(binding = 3) uniform sampler2D opaqueDepthTex;
layout(std140, binding = 4) uniform PeelData {
    vec4 peel;  // x: 1 when a previous layer exists
} peelData;
#endif

layout(std140, binding = 0) uniform ViewData {
    mat4 viewProj;
    vec4 lightDir;
    vec4 lightColor;
    vec4 eyePos;
    vec4 clip[6];     // world-space planes (xyz normal, w offset)
    ivec4 clipCount;  // x: number of planes
} view;

layout(std140, binding = 1) uniform ObjectData {
    mat4 model;
    mat4 normalMatrix;
    vec4 baseColor;
    vec4 material;
    ivec4 flags;      // x: shading model
} obj;

vec4 shadeColor()
{
    int shading = obj.flags.x;
    if (shading == 2) { // Unlit
        return obj.baseColor;
    }

    vec3 v = normalize(view.eyePos.xyz - vWorldPos);
    vec3 n = normalize(vNormal);
    if (shading == 1) {
        // Flat: face normal from derivatives of the world position. Its sign depends
        // on the backend's framebuffer orientation, so orient it towards the viewer.
        n = normalize(cross(dFdx(vWorldPos), dFdy(vWorldPos)));
        if (dot(n, v) < 0.0)
            n = -n;
    } else if (!gl_FrontFacing) {
        n = -n; // two-sided lighting for double-sided materials
    }
    if (shading == 3) { // Normals
        return vec4(n * 0.5 + 0.5, obj.baseColor.a);
    }
    vec3 l = normalize(view.lightDir.xyz);
    vec3 h = normalize(l + v);

    float ambient = obj.material.x;
    float diffuse = obj.material.y * max(dot(n, l), 0.0);
    float specular = obj.material.z * pow(max(dot(n, h), 0.0), max(obj.material.w, 1.0)) * step(0.0, dot(n, l));

    vec3 lit = obj.baseColor.rgb * (ambient + diffuse) * view.lightColor.rgb
             + vec3(specular) * view.lightColor.rgb;
    return vec4(lit, obj.baseColor.a);
}

void main()
{
    // discard before shading so clipped fragments never reach the blend stage
    for (int i = 0; i < view.clipCount.x; ++i)
        if (dot(view.clip[i].xyz, vWorldPos) + view.clip[i].w < 0.0)
            discard;
    vec4 c = shadeColor();
#ifdef MVX_PEEL
    ivec2 px = ivec2(gl_FragCoord.xy);
    if (gl_FragCoord.z >= texelFetch(opaqueDepthTex, px, 0).r)
        discard;
    if (peelData.peel.x > 0.5 && gl_FragCoord.z <= texelFetch(prevDepthTex, px, 0).r + 2e-7)
        discard;
    fragColor = vec4(c.rgb * c.a, c.a);
#elif defined(MVX_OIT)
    float a = c.a;
    float z = length(view.eyePos.xyz - vWorldPos);           // mm
    float w = a * clamp(0.03 / (1e-5 + pow(z / 200.0, 4.0)), 1e-2, 3e3);
    accumColor = vec4(c.rgb * a * w, a * w);                 // blended additively
    coverage = vec4(a);                                      // c' = a + c * (1 - a)
#elif defined(MVX_ABUFFER)
    abAppend(vec4(c.rgb * c.a, c.a), gl_FragCoord.z, MVX_AB_SURFACES);
#else
    fragColor = c;
#endif
}
