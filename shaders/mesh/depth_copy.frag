// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

// Copies the single-sampled opaque depth into an R32F colour image (OpaqueDepth).
layout(location = 0) out vec4 fragColor;
layout(binding = 0) uniform sampler2D depthTex;

void main()
{
    fragColor = vec4(texelFetch(depthTex, ivec2(gl_FragCoord.xy), 0).r, 0.0, 0.0, 0.0);
}
