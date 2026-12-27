// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Shared by segmentation.frag (drawing) and segmentation_pick.frag (picking), so that both agree voxel for voxel:
// the uniform block, the label palette and the voxel traversal. Include after volume_common.glsl.

layout(std140, binding = 0) uniform SegmentationData {
    MVX_VOLUME_COMMON_FIELDS
    ivec4 dims;      // xyz: voxels, w: clip planes in use
    uvec4 control;   // x: style (0 filled, 1 boundary), y: highlighted label, z: pick policy, w: pick target label
    uvec4 pickInfo;  // x: first column of this segmentation, y: include transparent, z: include background
    vec4 boundary;   // x: outline width (pixels)
    vec4 pickNdc;    // xy: the picked pixel's centre in NDC
    vec4 clip[6];    // clip planes in texture space: keep dot(xyz, p) + w >= 0
} u;

layout(binding = 1) uniform usampler3D labelTex;
layout(binding = 2) uniform usampler3D blockTex;  // 1 where a block of MVX_BLOCK^3 voxels holds a label

#define MVX_BLOCK 8
#define MVX_VISIBLE 1u
#define MVX_PICKABLE 2u

struct PaletteEntry {
    uint id;
    uint flags;
    float opacity;
    uint pad;
    vec4 color;
};
layout(std430, binding = 3) readonly buffer Palette {
    uvec4 paletteHeader;       // x: entries, sorted by id
    PaletteEntry entries[];
};

// keep in step with mvx::defaultLabelColor()
vec3 defaultColor(uint id)
{
    uint h = id * 2654435761u;
    return vec3(0.25) + 0.75 * vec3(float((h >> 24) & 255u), float((h >> 16) & 255u), float((h >> 8) & 255u)) / 255.0;
}

uint cachedId = 0u;
PaletteEntry cachedEntry;

// The table entry of a non-zero label (consecutive voxels mostly repeat it).
PaletteEntry labelInfo(uint id)
{
    if (id == cachedId)
        return cachedEntry;
    cachedId = id;
    int lo = 0, hi = int(paletteHeader.x) - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        uint at = entries[mid].id;
        if (at == id) {
            cachedEntry = entries[mid];
            return cachedEntry;
        }
        if (at < id)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    cachedEntry = PaletteEntry(id, MVX_VISIBLE | MVX_PICKABLE, 1.0, 0u, vec4(defaultColor(id), 1.0));
    return cachedEntry;
}

// Narrows [t0, t1] to the part of the ray that the clip planes keep.
bool clipRay(vec3 origin, vec3 dir, inout float t0, inout float t1)
{
    for (int i = 0; i < u.dims.w; ++i) {
        float f = dot(u.clip[i].xyz, origin) + u.clip[i].w;
        float rate = dot(u.clip[i].xyz, dir);
        if (abs(rate) < 1e-12) {
            if (f < 0.0)
                return false;
        } else if (rate > 0.0) {
            t0 = max(t0, -f / rate);
        } else {
            t1 = min(t1, -f / rate);
        }
    }
    return t1 > t0;
}

// Voxel traversal (Amanatides and Woo): every voxel the ray passes through, in order, each exactly once.
struct Walk {
    vec3 origin;   // voxel index space: voxel i covers [i, i + 1)
    vec3 dir;      // per unit of the ray parameter
    ivec3 cell;
    ivec3 inc;
    vec3 tNext;    // parameter at which the ray leaves `cell`, per axis
    vec3 tDelta;
    float t;       // parameter at which the ray entered `cell`
    float tEnd;
    int axis;      // axis of the face it entered through, -1 where the walk started inside
    int steps;
};

Walk walkStart(vec3 originTex, vec3 dirTex, float t0, float t1)
{
    Walk w;
    w.origin = originTex * vec3(u.dims.xyz);
    w.dir = dirTex * vec3(u.dims.xyz);
    w.dir = mix(w.dir, vec3(1e-9), lessThan(abs(w.dir), vec3(1e-9)));
    // a ten thousandth of a voxel inside, so that a start on a face picks the voxel the ray goes into
    vec3 start = w.origin + w.dir * (t0 + 1e-4 / length(w.dir));
    w.cell = clamp(ivec3(floor(start)), ivec3(0), u.dims.xyz - 1);
    w.inc = ivec3(sign(w.dir));
    w.tNext = (vec3(w.cell) + step(0.0, w.dir) - w.origin) / w.dir;
    w.tDelta = abs(1.0 / w.dir);
    w.t = t0;
    w.tEnd = t1;
    w.axis = -1;
    w.steps = u.dims.x + u.dims.y + u.dims.z + 8;
    return w;
}

float walkExit(Walk w)
{
    return min(min(min(w.tNext.x, w.tNext.y), w.tNext.z), w.tEnd);
}

bool walkAdvance(inout Walk w)
{
    int a = w.tNext.x <= w.tNext.y ? (w.tNext.x <= w.tNext.z ? 0 : 2) : (w.tNext.y <= w.tNext.z ? 1 : 2);
    w.t = w.tNext[a];
    w.tNext[a] += w.tDelta[a];
    w.cell[a] += w.inc[a];
    w.axis = a;
    return --w.steps > 0 && w.t < w.tEnd && w.cell[a] >= 0 && w.cell[a] < u.dims[a];
}

// Moves to the next voxel, jumping over the rest of the current block when it holds no label.
bool walkNext(inout Walk w)
{
    ivec3 block = w.cell / MVX_BLOCK;
    if (texelFetch(blockTex, block, 0).r != 0u)
        return walkAdvance(w);
    ivec3 first = block * MVX_BLOCK;
    vec3 face = vec3(first) + step(0.0, w.dir) * float(MVX_BLOCK);
    vec3 leave = (face - w.origin) / w.dir;
    int a = leave.x <= leave.y ? (leave.x <= leave.z ? 0 : 2) : (leave.y <= leave.z ? 1 : 2);
    float t = max(leave[a], w.t);
    if (--w.steps <= 0 || t >= w.tEnd)
        return false;
    ivec3 cell = clamp(ivec3(floor(w.origin + w.dir * t)), first, min(first + MVX_BLOCK - 1, u.dims.xyz - 1));
    cell[a] = w.inc[a] > 0 ? first[a] + MVX_BLOCK : first[a] - 1;
    if (cell[a] < 0 || cell[a] >= u.dims[a])
        return false;
    w.cell = cell;
    w.t = t;
    w.axis = a;
    w.tNext = (vec3(cell) + step(0.0, w.dir) - w.origin) / w.dir;
    return true;
}
