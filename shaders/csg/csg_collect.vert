// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 450

// GPU CSG, step 1: rasterize an operand's surface (both faces) into per-pixel fragment records.

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out float vViewDepth;
layout(location = 2) flat out uint vInfo;

layout(std140, binding = 0) uniform ViewData {
    mat4 viewProj;
    mat4 view;
    mat4 invViewProj;
    vec4 eye;
    vec4 lightDir;
    vec4 lightColor;
    uvec4 dims;   // x: width, y: height, z: fragments per pixel, w: bases
    vec4 params;  // x: tolerance abs, y: tolerance rel, z: max layers, w: pass (0 opaque stacks, 1 translucent)
} v;

struct Object {
    mat4 model;
    mat4 normalMatrix;
    uvec4 ids;    // x: global operand index, y: base index
};

// One draw per operand with firstInstance = operand index: no descriptor changes between the draws
// (QRhi would insert a barrier inside the render pass for the storage buffers).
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
