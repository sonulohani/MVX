// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vWorldPos;

layout(location = 0) out vec4 fragColor;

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

void main()
{
    for (int i = 0; i < view.clipCount.x; ++i)
        if (dot(view.clip[i].xyz, vWorldPos) + view.clip[i].w < 0.0)
            discard;

    int shading = obj.flags.x;
    if (shading == 2) { // Unlit
        fragColor = obj.baseColor;
        return;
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
        fragColor = vec4(n * 0.5 + 0.5, obj.baseColor.a);
        return;
    }
    vec3 l = normalize(view.lightDir.xyz);
    vec3 h = normalize(l + v);

    float ambient = obj.material.x;
    float diffuse = obj.material.y * max(dot(n, l), 0.0);
    float specular = obj.material.z * pow(max(dot(n, h), 0.0), max(obj.material.w, 1.0)) * step(0.0, dot(n, l));

    vec3 lit = obj.baseColor.rgb * (ambient + diffuse) * view.lightColor.rgb
             + vec3(specular) * view.lightColor.rgb;
    fragColor = vec4(lit, obj.baseColor.a);
}
