// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(std140, binding = 0) uniform View {
    mat4 viewProj;
    vec4 right;
    vec4 up;
} view;

layout(std140, binding = 1) uniform Item {
    vec4 centerSize;   // xyz world position, w half size
    vec4 color;
} item;

layout(location = 0) out vec4 vColor;

void main()
{
    vec2 c = vec2(float(gl_VertexIndex & 1) * 2.0 - 1.0, float((gl_VertexIndex >> 1) & 1) * 2.0 - 1.0);
    vec3 p = item.centerSize.xyz + (view.right.xyz * c.x + view.up.xyz * c.y) * item.centerSize.w;
    gl_Position = view.viewProj * vec4(p, 1.0);
    vColor = item.color;
}
