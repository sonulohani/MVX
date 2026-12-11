// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec3 vWorldPos;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform PickView {
    mat4 viewProj;
    vec4 clip[6];
    ivec4 clipCount;
} view;

layout(std140, binding = 1) uniform PickObject {
    mat4 model;
    ivec4 id;   // x: 1-based item index
} obj;

void main()
{
    for (int i = 0; i < view.clipCount.x; ++i)
        if (dot(view.clip[i].xyz, vWorldPos) + view.clip[i].w < 0.0)
            discard;
    fragColor = vec4(vWorldPos, float(obj.id.x)); // float is exact for ids below 2^24
}
