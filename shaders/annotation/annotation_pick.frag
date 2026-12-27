// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec3 vWorld;
layout(location = 1) flat in uint vPrimitive;
layout(location = 2) flat in uint vKind;
layout(location = 3) flat in float vDistance;

layout(location = 0) out uvec4 outId;       // x: primitive + 1, y: 0 capsule / 1 triangle
layout(location = 1) out vec4 outPosition;  // xyz: world, w: screen distance (px)

void main()
{
    outId = uvec4(vPrimitive + 1u, vKind, 0u, 0u);
    outPosition = vec4(vWorld, vDistance);
}
