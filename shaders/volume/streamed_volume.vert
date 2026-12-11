// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) out vec3 vTex;

layout(std140, binding = 0) uniform StreamedVolumeData {
    mat4 viewProj;      // world -> clip
    mat4 texToWorld;    // level-0 unit box in texture space -> world
    mat4 gradToWorld;   // texture-space gradient -> world-space gradient (linear part)
    vec4 eyeTex;        // xyz: eye in texture space, w: 1 when the eye is inside the box
    vec4 lightDir;      // xyz: direction towards the light (world)
    vec4 encoding;      // x, y: windowed = texel * x + y
    vec4 params;        // x: step (mm), y: reference step (mm), z: opacity scale, w: mode
    vec4 extentMm;      // xyz: box size in mm
    vec4 invDims;       // xyz: one level-0 voxel in texture space, w: shaded
    vec4 plane;         // slice plane in texture space: dot(xyz, p) = w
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
