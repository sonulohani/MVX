// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

// The landmark's square, as landmark.vert draws it, seen through a matrix cropped to the picked pixel.
layout(std140, binding = 0) uniform Pick {
    mat4 viewProj;
    vec4 right;
    vec4 up;
    vec4 centerSize;
} u;

layout(location = 0) out vec3 vWorld;

void main()
{
    vec2 c = vec2(float(gl_VertexIndex & 1) * 2.0 - 1.0, float((gl_VertexIndex >> 1) & 1) * 2.0 - 1.0);
    vWorld = u.centerSize.xyz + (u.right.xyz * c.x + u.up.xyz * c.y) * u.centerSize.w;
    gl_Position = u.viewProj * vec4(vWorld, 1.0);
}
