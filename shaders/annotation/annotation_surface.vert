// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;     // zero = unlit
layout(location = 2) in vec4 color;

layout(std140, binding = 0) uniform AnnotationData {
    mat4 viewProj;
    vec4 viewport;
    vec4 anchorScale;
    vec4 light;         // xyz: direction to the light (world), w: opacity multiplier
} u;

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec3 vNormal;

void main()
{
    vec3 p = u.anchorScale.xyz + position * u.anchorScale.w;
    gl_Position = u.viewProj * vec4(p, 1.0);
    if (u.viewport.z < 0.5)
        gl_Position.z = 0.0;
    vColor = vec4(color.rgb, color.a * u.light.w);
    vNormal = normal;
}
