// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vNormal;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform AnnotationData {
    mat4 viewProj;
    vec4 viewport;
    vec4 anchorScale;
    vec4 light;
} u;

void main()
{
    vec3 rgb = vColor.rgb;
    float lenN = length(vNormal);
    if (lenN > 0.5) {
        vec3 n = vNormal / lenN;
        float diffuse = max(dot(n, normalize(u.light.xyz)), 0.0);
        rgb *= 0.30 + 0.70 * diffuse;
        rgb += vec3(0.08) * pow(diffuse, 16.0);
    }
    fragColor = vec4(rgb, vColor.a);
}
