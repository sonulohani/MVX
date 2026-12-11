// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) out vec4 fragColor;

layout(binding = 0) uniform sampler2D layerTex;

void main()
{
    // premultiplied colour of one peeled layer, blended with One / OneMinusSrcAlpha
    fragColor = texelFetch(layerTex, ivec2(gl_FragCoord.xy), 0);
}
