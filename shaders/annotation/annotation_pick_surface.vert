// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

// Picking of annotation triangles, pulled from storage buffers so that the triangle index is known without
// gl_PrimitiveID (which needs the geometryShader feature).

layout(std140, binding = 0) uniform AnnotationPickData {
    mat4 viewProj;      // capsules: the item's; surfaces: cropped to the picked pixel
    vec4 viewport;      // xy: size in px, zw: centre of the picked pixel (px)
    vec4 anchorScale;   // xyz: anchor, w: scale applied to the local coordinates
    vec4 params;        // x: tolerance (px), y: 1 = indexed surface
} u;

layout(std430, binding = 1) readonly buffer Vertices { uint data[]; } vertices;  // AnnotationVertex: 7 words
layout(std430, binding = 2) readonly buffer Indices { uint data[]; } indices;

layout(location = 0) out vec3 vWorld;
layout(location = 1) flat out uint vPrimitive;
layout(location = 2) flat out uint vKind;
layout(location = 3) flat out float vDistance;

void main()
{
    uint v = u.params.y > 0.5 ? indices.data[gl_VertexIndex] : uint(gl_VertexIndex);
    vec3 p = vec3(uintBitsToFloat(vertices.data[v * 7u]), uintBitsToFloat(vertices.data[v * 7u + 1u]),
                  uintBitsToFloat(vertices.data[v * 7u + 2u]));
    vWorld = u.anchorScale.xyz + p * u.anchorScale.w;
    vPrimitive = uint(gl_VertexIndex) / 3u;
    vKind = 1u;
    vDistance = 0.0;
    gl_Position = u.viewProj * vec4(vWorld, 1.0);
    gl_Position.z = 0.0; // distance 0, as the capsules encode it
    if ((vertices.data[v * 7u + 6u] >> 24) == 0u)
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // fully transparent
}
