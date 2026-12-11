// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;

layout(location = 0) out vec3 vWorldPos;

layout(std140, binding = 0) uniform PickView {
    mat4 viewProj;    // already cropped to the picked pixel
    vec4 clip[6];
    ivec4 clipCount;
} view;

layout(std140, binding = 1) uniform PickObject {
    mat4 model;
    ivec4 idBytes;    // the 32-bit pick id, one byte per component (little endian)
} obj;

void main()
{
    vec4 world = obj.model * vec4(position, 1.0);
    vWorldPos = world.xyz;
    gl_Position = view.viewProj * world;
}
