// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 450

// Resolves a multisampled opaque depth into an R32F colour image: the nearest sample wins (OpaqueDepth).
layout(location = 0) out vec4 fragColor;
layout(binding = 0) uniform sampler2DMS depthTex;

void main()
{
    ivec2 px = ivec2(gl_FragCoord.xy);
    int n = textureSamples(depthTex);
    float d = 1.0;
    for (int i = 0; i < n; ++i)
        d = min(d, texelFetch(depthTex, px, i).r);
    fragColor = vec4(d, 0.0, 0.0, 0.0);
}
