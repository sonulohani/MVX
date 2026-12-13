// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 450

// GPU CSG picking, step 1: rasterize an operand (both faces) into the picked pixel's fragment list.
// Same record format and operand indexing as csg_collect, but into pick-private 1-pixel storage.

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out float vViewDepth;
layout(location = 2) flat out uint vInfo;

layout(std140, binding = 0) uniform ViewData {
    mat4 viewProj;    // cropped to the picked pixel
    mat4 view;
    vec4 params;      // x: fragments per pixel
    uvec4 dims;       // x: fragments per pixel, y: bases
} v;

struct Object {
    mat4 model;
    mat4 normalMatrix;
    uvec4 ids;    // x: global operand index, y: base index
};

layout(std140, binding = 1) uniform ObjectData {
    Object objs[32];
} o;

void main()
{
    Object obj = o.objs[gl_InstanceIndex];
    vec4 world = obj.model * vec4(position, 1.0);
    vInfo = obj.ids.x | (obj.ids.y << 8);
    vNormal = mat3(obj.normalMatrix) * normal;
    vViewDepth = -(v.view * world).z;
    gl_Position = v.viewProj * world;
}
