// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440
#extension GL_GOOGLE_include_directive : require
#include "../volume/volume_common.glsl"
#include "segmentation_common.glsl"

// Picks one label map along the pixel's ray. Column k of the segmentation answers with its k-th hit
// (SegmentationPickPolicy::AllRegions; the other policies only have column 0).

layout(location = 0) out vec4 outPosition; // texture space position, w = 1 when something was picked
layout(location = 1) out uvec4 outLabel;   // label, voxel i, j, k
layout(location = 2) out uvec4 outExtra;   // previous label, face axis (3: none)

vec3 unproject(float depth)
{
    vec4 h = u.ndcToTex * vec4(u.pickNdc.xy, depth, 1.0);
    return h.xyz / h.w;
}

// The label if it can be picked, else background.
uint pickableLabel(uint id)
{
    if (id == 0u)
        return 0u;
    PaletteEntry e = labelInfo(id);
    uint need = MVX_VISIBLE | MVX_PICKABLE;
    return (e.flags & need) == need && (e.opacity > 0.0 || u.pickInfo.y != 0u) ? id : 0u;
}

void report(vec3 p, uint id, ivec3 cell, uint previous, int axis)
{
    outPosition = vec4(p, 1.0);
    outLabel = uvec4(id, uvec3(cell));
    outExtra = uvec4(previous, axis < 0 ? 3u : uint(axis), 0u, 0u);
}

void main()
{
    outPosition = vec4(0.0);
    outLabel = uvec4(0u);
    outExtra = uvec4(0u);
    int column = int(gl_FragCoord.x) - int(u.pickInfo.x);

    vec3 origin = unproject(0.0);
    vec3 dir = normalize(unproject(1.0) - origin);
    vec3 dd = mix(dir, vec3(1e-9), lessThan(abs(dir), vec3(1e-9)));
    vec3 a = (vec3(0.0) - origin) / dd, b = (vec3(1.0) - origin) / dd;
    vec3 lo = min(a, b), hi = max(a, b);
    float box = max(max(lo.x, lo.y), lo.z);
    float tMin = max(box, 0.0);
    float tMax = min(min(hi.x, hi.y), hi.z);
    int entryAxis = lo.x >= lo.y ? (lo.x >= lo.z ? 0 : 2) : (lo.y >= lo.z ? 1 : 2);
    if (tMax <= tMin || !clipRay(origin, dir, tMin, tMax))
        return;
    if (tMin != box)
        entryAxis = -1; // the camera is inside, or a clip plane cuts here

    if (int(u.params.w + 0.5) == 2) { // slice
        float denom = dot(u.plane.xyz, dir);
        if (column != 0 || abs(denom) < 1e-9)
            return;
        float t = (u.plane.w - dot(u.plane.xyz, origin)) / denom;
        if (t < tMin || t > tMax)
            return;
        vec3 p = origin + dir * t;
        ivec3 cell = clamp(ivec3(floor(p * vec3(u.dims.xyz))), ivec3(0), u.dims.xyz - 1);
        uint raw = texelFetch(labelTex, cell, 0).r;
        uint id = pickableLabel(raw);
        if (id != 0u || (raw == 0u && u.pickInfo.z != 0u))
            report(p, id, cell, 0u, -1);
        return;
    }

    uint policy = u.control.z; // SegmentationPickPolicy
    uint previous = 0u;
    ivec3 previousCell = ivec3(0);
    bool first = true;
    int region = 0;
    Walk w = walkStart(origin, dir, tMin, tMax);
    w.axis = entryAxis;
    for (;;) {
        uint id = pickableLabel(texelFetch(labelTex, w.cell, 0).r);
        if (id != previous) {
            vec3 p = origin + dir * w.t;
            if (policy == 0u) {                      // FirstVisible
                report(p, id, w.cell, previous, w.axis);
                return;
            } else if (policy == 1u) {               // SpecificLabel
                if (id == u.control.w) {
                    report(p, id, w.cell, previous, w.axis);
                    return;
                }
            } else if (policy == 2u) {               // FirstBoundary: the labelled side of the face
                if (!first) {
                    if (id != 0u)
                        report(p, id, w.cell, previous, w.axis);
                    else
                        report(p, previous, previousCell, id, w.axis);
                    return;
                }
            } else if (id != 0u) {                   // AllRegions
                if (region == column) {
                    report(p, id, w.cell, previous, w.axis);
                    return;
                }
                ++region;
            }
        }
        first = false;
        previous = id;
        previousCell = w.cell;
        if (!walkNext(w))
            break;
    }
}
