// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Shared by volume.* and streamed_volume.*: the uniform block prefix, the per-pixel ray, its clipping against the
// depth interval of a translucent contributor (docs/unified_transparency.md), and the output of the result.
//
// The box is rasterised and every fragment rebuilds the ray of its pixel from the inverse view-projection
// (`ndcToTex`), so perspective and orthographic cameras, a camera inside the box and the near plane all behave the
// same. Only the fragment of the *exit* face draws (it exists for every pixel the box covers). The ray is clipped
// to the box, the opaque scene depth and, for slabs between depth-peeling layers, the (near, far) depth textures.

#define MVX_VOLUME_COMMON_FIELDS \
    mat4 viewProj;      /* world -> clip */ \
    mat4 texToWorld;    /* unit box in texture space -> world */ \
    mat4 gradToWorld;   /* texture-space gradient -> world-space gradient (linear part) */ \
    mat4 ndcToTex;      /* (ndc.xy, depth, 1) -> texture space (homogeneous) */ \
    vec4 eyeTex;        /* xyz: eye in texture space (OIT weight only) */ \
    vec4 lightDir;      /* xyz: direction towards the light (world) */ \
    vec4 encoding;      /* x, y: windowed = texel * x + y */ \
    vec4 params;        /* x: step (mm), y: reference step (mm), z: opacity scale, w: mode */ \
    vec4 extentMm;      /* xyz: box size in mm */ \
    vec4 invDims;       /* xyz: one voxel in texture space, w: shaded */ \
    vec4 plane;         /* slice plane in texture space: dot(xyz, p) = w */ \
    vec4 viewport;      /* xy: view size in pixels */

#ifdef MVX_VOLUME_FRAGMENT

layout(binding = 8) uniform sampler2D opaqueDepthTex;  // R32F copy of the opaque depth (1 = nothing)
layout(binding = 9) uniform sampler2D nearDepthTex;    // exclusive lower bound (depth-peeling slabs)
layout(binding = 10) uniform sampler2D farDepthTex;    // exclusive upper bound
layout(std140, binding = 11) uniform SlabData {
    vec4 bounds;  // x: 1 when nearDepthTex bounds the ray, y: 1 when farDepthTex does
} slab;

#ifdef MVX_OIT
layout(location = 0) out vec4 accumColor;
layout(location = 1) out vec4 coverage;
#else
layout(location = 0) out vec4 fragColor;
#endif

struct Ray {
    vec3 origin;   // on the near plane, texture space
    vec3 dir;      // unit length in texture space
    float tMin;
    float tMax;
};

bool intersectUnitBox(vec3 o, vec3 d, out float t0, out float t1)
{
    vec3 dd = mix(d, vec3(1e-9), lessThan(abs(d), vec3(1e-9)));
    vec3 inv = 1.0 / dd;
    vec3 a = (vec3(0.0) - o) * inv, b = (vec3(1.0) - o) * inv;
    vec3 tmin = min(a, b), tmax = max(a, b);
    t0 = max(max(tmin.x, tmin.y), tmin.z);
    t1 = min(min(tmax.x, tmax.y), tmax.z);
    return t1 > t0;
}

vec3 unprojectToTex(mat4 ndcToTex, vec2 ndc, float depth)
{
    vec4 h = ndcToTex * vec4(ndc, depth, 1.0);
    return h.xyz / h.w;
}

// Builds the pixel's ray clipped to [tMin, tMax]. Returns false when nothing of this volume lies in the interval.
bool setupRay(mat4 ndcToTex, vec2 viewportPx, vec3 vTex, out Ray r)
{
    vec2 ndc = gl_FragCoord.xy / viewportPx * 2.0 - 1.0;
    r.origin = unprojectToTex(ndcToTex, ndc, 0.0);
    r.dir = normalize(unprojectToTex(ndcToTex, ndc, 1.0) - r.origin);
    float t0, t1;
    if (!intersectUnitBox(r.origin, r.dir, t0, t1))
        return false;
    // keep only the fragment of the face the ray leaves through (the entry face would draw it twice)
    if (abs(dot(vTex - r.origin, r.dir) - t1) > 2e-3)
        return false;
    r.tMin = max(t0, 0.0);
    r.tMax = t1;

    ivec2 px = ivec2(gl_FragCoord.xy);
    float zFar = texelFetch(opaqueDepthTex, px, 0).r;
    if (slab.bounds.y > 0.5)
        zFar = min(zFar, texelFetch(farDepthTex, px, 0).r);
    if (zFar < 1.0)
        r.tMax = min(r.tMax, dot(unprojectToTex(ndcToTex, ndc, zFar) - r.origin, r.dir));
    if (slab.bounds.x > 0.5) {
        float zNear = texelFetch(nearDepthTex, px, 0).r;
        if (zNear >= 1.0)
            return false;
        r.tMin = max(r.tMin, dot(unprojectToTex(ndcToTex, ndc, zNear) - r.origin, r.dir));
    }
    return r.tMax > r.tMin;
}

// Writes the premultiplied colour of this pixel's contribution. `midTex` (a point inside the interval) gives
// the OIT weight its distance.
void emitTranslucent(vec4 premultiplied, vec3 eyeTex, vec3 extentMm, vec3 midTex)
{
#ifdef MVX_OIT
    float a = premultiplied.a;
    if (a <= 0.0)
        discard;
    float z = length((midTex - eyeTex) * extentMm);          // mm
    float w = a * clamp(0.03 / (1e-5 + pow(z / 200.0, 4.0)), 1e-2, 3e3);
    accumColor = vec4(premultiplied.rgb * w, a * w);         // blended additively
    coverage = vec4(a);                                      // c' = a + c * (1 - a)
#else
    fragColor = premultiplied;
#endif
}

#endif // MVX_VOLUME_FRAGMENT
