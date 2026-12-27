// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

// Non-indexed draw of 3 * triangles vertices: the indices and vertices are pulled from the mesh's own buffers so
// that the triangle index and the barycentric coordinates are known without gl_PrimitiveID (which would need the
// geometryShader feature).

layout(std140, binding = 0) uniform PickView {
    mat4 viewProj;    // already cropped to the picked pixel
    vec4 clip[6];
    ivec4 clipCount;
} view;

layout(std140, binding = 1) uniform PickObject {
    mat4 model;
    mat4 normalMatrix; // inverse transpose of the model matrix
    uvec4 id;          // x: 1-based item index
    vec4 params;       // x: sign of the model matrix determinant
} obj;

layout(std430, binding = 2) readonly buffer PickVertices { float v[]; } vertices; // position, normal
layout(std430, binding = 3) readonly buffer PickIndices { uint i[]; } indices;

layout(location = 0) out vec3 vWorldPos;
layout(location = 1) out vec3 vLocalPos;
layout(location = 2) out vec3 vNormal;
layout(location = 3) out vec3 vBary;
layout(location = 4) flat out uvec4 vTriangle;  // xyz: vertex indices, w: triangle
layout(location = 5) flat out vec3 vCorner0;
layout(location = 6) flat out vec3 vCorner1;
layout(location = 7) flat out vec3 vCorner2;

vec3 position(uint i) { return vec3(vertices.v[6u * i], vertices.v[6u * i + 1u], vertices.v[6u * i + 2u]); }

void main()
{
    uint corner = uint(gl_VertexIndex) % 3u;
    uint triangle = uint(gl_VertexIndex) / 3u;
    uvec3 t = uvec3(indices.i[3u * triangle], indices.i[3u * triangle + 1u], indices.i[3u * triangle + 2u]);
    uint index = t[corner];
    vec3 local = position(index);
    vec3 normal = vec3(vertices.v[6u * index + 3u], vertices.v[6u * index + 4u], vertices.v[6u * index + 5u]);
    vec4 world = obj.model * vec4(local, 1.0);
    vWorldPos = world.xyz;
    vLocalPos = local;
    vNormal = mat3(obj.normalMatrix) * normal;
    vBary = vec3(0.0);
    vBary[corner] = 1.0;
    vTriangle = uvec4(t, triangle);
    vCorner0 = (obj.model * vec4(position(t.x), 1.0)).xyz;
    vCorner1 = (obj.model * vec4(position(t.y), 1.0)).xyz;
    vCorner2 = (obj.model * vec4(position(t.z), 1.0)).xyz;
    gl_Position = view.viewProj * world;
}
