// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec3 vColor;
layout(location = 0) out vec4 fragColor;

void main()
{
    fragColor = vec4(vColor, 1.0);
}
