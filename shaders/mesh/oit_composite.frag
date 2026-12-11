// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) out vec4 fragColor;

layout(binding = 0) uniform sampler2D accumTex;
layout(binding = 1) uniform sampler2D coverageTex;

void main()
{
    ivec2 px = ivec2(gl_FragCoord.xy);
    float coverage = texelFetch(coverageTex, px, 0).r;
    if (coverage <= 0.0)
        discard;
    vec4 accum = texelFetch(accumTex, px, 0);
    vec3 average = accum.rgb / max(accum.a, 1e-5);
    fragColor = vec4(average, clamp(coverage, 0.0, 1.0)); // blended with SrcAlpha / OneMinusSrcAlpha
}
