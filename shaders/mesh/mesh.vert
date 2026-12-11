// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec3 vWorldPos;

layout(std140, binding = 0) uniform ViewData {
    mat4 viewProj;
    vec4 lightDir;    // xyz: direction towards the light (world)
    vec4 lightColor;
    vec4 eyePos;
    vec4 clip[6];     // world-space planes (xyz normal, w offset)
    ivec4 clipCount;  // x: number of planes
} view;

layout(std140, binding = 1) uniform ObjectData {
    mat4 model;
    mat4 normalMatrix;
    vec4 baseColor;   // rgb, a = base alpha * opacity
    vec4 material;    // ambient, diffuse, specular, shininess
    ivec4 flags;      // x: shading model
} obj;

void main()
{
    vec4 world = obj.model * vec4(position, 1.0);
    vWorldPos = world.xyz;
    vNormal = mat3(obj.normalMatrix) * normal;
    gl_Position = view.viewProj * world;
}
