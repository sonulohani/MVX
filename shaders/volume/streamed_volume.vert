// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440
#extension GL_GOOGLE_include_directive : require
#include "volume_common.glsl"

layout(location = 0) out vec3 vTex;

layout(std140, binding = 0) uniform StreamedVolumeData {
    MVX_VOLUME_COMMON_FIELDS
    vec4 dims0;         // xyz: level-0 voxels, w: brick size
    vec4 cellSize;      // xyz: one page table cell (brick) in texture space, w: brick border
    vec4 atlasInfo;     // xyz: brick atlas size in texels, w: texels per slot edge
    vec4 pageInfo;      // xyz: page table size in cells
} u;

const vec3 corners[8] = vec3[8](vec3(0, 0, 0), vec3(1, 0, 0), vec3(1, 1, 0), vec3(0, 1, 0),
                                vec3(0, 0, 1), vec3(1, 0, 1), vec3(1, 1, 1), vec3(0, 1, 1));
const int indices[36] = int[36](0, 2, 1, 0, 3, 2,  4, 5, 6, 4, 6, 7,  0, 1, 5, 0, 5, 4,
                                3, 6, 2, 3, 7, 6,  0, 4, 7, 0, 7, 3,  1, 2, 6, 1, 6, 5);

void main()
{
    vec3 t = corners[indices[gl_VertexIndex]];
    vTex = t;
    gl_Position = u.viewProj * (u.texToWorld * vec4(t, 1.0));
}
