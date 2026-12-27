// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440

layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vLocalPos;
layout(location = 2) in vec3 vNormal;
layout(location = 3) in vec3 vBary;
layout(location = 4) flat in uvec4 vTriangle;
layout(location = 5) flat in vec3 vCorner0;
layout(location = 6) flat in vec3 vCorner1;
layout(location = 7) flat in vec3 vCorner2;

layout(location = 0) out uvec4 outIds;   // item (0 = nothing), triangle, nearest vertex, face normal (octahedral)
layout(location = 1) out vec4 outWorld;  // world position, barycentric x
layout(location = 2) out vec4 outNormal; // world normal, barycentric y
layout(location = 3) out vec4 outLocal;  // mesh space position, barycentric z

layout(std140, binding = 0) uniform PickView {
    mat4 viewProj;
    vec4 clip[6];
    ivec4 clipCount;
} view;

layout(std140, binding = 1) uniform PickObject {
    mat4 model;
    mat4 normalMatrix;
    uvec4 id;
    vec4 params;
} obj;

uint packNormal(vec3 n)
{
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    vec2 o = n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
    return packSnorm2x16(o);
}

void main()
{
    for (int i = 0; i < view.clipCount.x; ++i)
        if (dot(view.clip[i].xyz, vWorldPos) + view.clip[i].w < 0.0)
            discard;
    vec3 face = cross(vCorner1 - vCorner0, vCorner2 - vCorner0) * obj.params.x;
    face = dot(face, face) > 0.0 ? normalize(face) : vec3(0.0, 0.0, 1.0);
    vec3 n = dot(vNormal, vNormal) > 1e-20 ? normalize(vNormal) : face;

    uint nearest = vTriangle.x;
    float best = distance(vWorldPos, vCorner0);
    if (distance(vWorldPos, vCorner1) < best) {
        nearest = vTriangle.y;
        best = distance(vWorldPos, vCorner1);
    }
    if (distance(vWorldPos, vCorner2) < best)
        nearest = vTriangle.z;

    outIds = uvec4(obj.id.x, vTriangle.w, nearest, packNormal(face));
    outWorld = vec4(vWorldPos, vBary.x);
    outNormal = vec4(n, vBary.y);
    outLocal = vec4(vLocalPos, vBary.z);
}
