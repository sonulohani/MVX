// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 440
#extension GL_GOOGLE_include_directive : require
#define MVX_VOLUME_FRAGMENT
#include "../volume/volume_common.glsl"
#include "segmentation_common.glsl"

// Draws one label map: a slice through it, or the label regions along the view ray composited front to back.

layout(location = 0) in vec3 vTex;

#define MVX_REFERENCE_MM 5.0   // a label's opacity is what MVX_REFERENCE_MM of it covers (filled style)

// The label if it is drawn, else background.
uint drawnLabel(uint id)
{
    if (id == 0u)
        return 0u;
    PaletteEntry e = labelInfo(id);
    return (e.flags & MVX_VISIBLE) != 0u && e.opacity > 0.0 ? id : 0u;
}

uint labelAtTex(vec3 p)
{
    if (any(lessThan(p, vec3(0.0))) || any(greaterThanEqual(p, vec3(1.0))))
        return 0u;
    return texelFetch(labelTex, ivec3(p * vec3(u.dims.xyz)), 0).r;
}

// The drawn label where the pixel offset by `pixels` meets the slice plane.
uint sliceNeighbour(vec2 pixels)
{
    vec2 ndc = (gl_FragCoord.xy + pixels) / u.viewport.xy * 2.0 - 1.0;
    vec3 o = unprojectToTex(u.ndcToTex, ndc, 0.0);
    vec3 d = unprojectToTex(u.ndcToTex, ndc, 1.0) - o;
    float denom = dot(u.plane.xyz, d);
    if (abs(denom) < 1e-12)
        return 0u;
    return drawnLabel(labelAtTex(o + d * ((u.plane.w - dot(u.plane.xyz, o)) / denom)));
}

vec3 surfaceNormal(ivec3 cell, uint id, int axis, vec3 dir)
{
    vec3 g = vec3(0.0);
    for (int a = 0; a < 3; ++a) {
        ivec3 e = ivec3(0);
        e[a] = 1;
        float below = cell[a] > 0 && texelFetch(labelTex, cell - e, 0).r == id ? 1.0 : 0.0;
        float above = cell[a] + 1 < u.dims[a] && texelFetch(labelTex, cell + e, 0).r == id ? 1.0 : 0.0;
        g[a] = below - above;
    }
    if (dot(g, g) < 0.5) {
        if (axis < 0)
            return -dir;
        g[axis] = 1.0;
    }
    return mat3(u.gradToWorld) * (g * vec3(u.dims.xyz));
}

void main()
{
    Ray ray;
    if (!setupRay(u.ndcToTex, u.viewport.xy, vTex, ray) || !clipRay(ray.origin, ray.dir, ray.tMin, ray.tMax))
        discard;
    int mode = int(u.params.w + 0.5);
    beginRay(u.viewProj * u.texToWorld, u.ndcToTex, u.viewport.xy, ray, mode == 0);
    float opacity = u.params.z;
    float mmPerT = length(ray.dir * u.extentMm.xyz);

    if (mode == 2) { // slice
        float denom = dot(u.plane.xyz, ray.dir);
        if (abs(denom) < 1e-9)
            discard;
        float t = (u.plane.w - dot(u.plane.xyz, ray.origin)) / denom;
        if (t < ray.tMin || t > ray.tMax)
            discard;
        vec3 p = ray.origin + ray.dir * t;
        uint id = drawnLabel(labelAtTex(p));
        if (id == 0u)
            discard;
        PaletteEntry e = labelInfo(id);
        bool highlighted = id == u.control.y;
        vec3 color = e.color.rgb;
        float a = e.opacity * opacity;
        if (highlighted) {
            color = mix(color, vec3(1.0), 0.35);
            a = max(a, 0.75 * opacity);
        }
        bool edge = false;
        if (u.control.x == 1u || highlighted) {
            float r = u.boundary.x * (highlighted ? 1.5 : 1.0);
            edge = sliceNeighbour(vec2(r, 0)) != id || sliceNeighbour(vec2(-r, 0)) != id ||
                   sliceNeighbour(vec2(0, r)) != id || sliceNeighbour(vec2(0, -r)) != id;
        }
        if (edge) {
            color = highlighted ? vec3(1.0) : e.color.rgb;
            a = opacity;
        } else if (u.control.x == 1u) {
            discard;
        }
        a = clamp(a, 0.0, 1.0);
        // a touch in front of the plane, so that the A-buffer composes it over the image on the same plane
        emitTranslucent(vec4(color * a, a), u.eyeTex.xyz, u.extentMm.xyz, ray.origin + ray.dir * (t - 0.05 / mmPerT));
        return;
    }

    vec3 light = normalize(u.lightDir.xyz);
    vec4 acc = vec4(0.0);
    uint previous = 0u;
    float shade = 1.0;
    Walk w = walkStart(ray.origin, ray.dir, ray.tMin, ray.tMax);
    for (;;) {
        uint id = drawnLabel(texelFetch(labelTex, w.cell, 0).r);
        if (id != 0u) {
            cutBefore(acc, ray, w.t);
            bool entered = id != previous;
            PaletteEntry e = labelInfo(id);
            bool highlighted = id == u.control.y;
            vec3 color = e.color.rgb;
            float a = e.opacity;
            if (highlighted) {
                color = mix(color, vec3(1.0), 0.35);
                a = max(a, 0.85);
            }
            a *= opacity;
            if (entered && u.invDims.w > 0.5) {
                vec3 n = surfaceNormal(w.cell, id, w.axis, ray.dir);
                shade = dot(n, n) > 1e-12 ? 0.35 + 0.65 * abs(dot(normalize(n), light)) : 1.0;
            }
            if (u.control.x == 1u)
                a = entered ? a : 0.0;
            else
                a = 1.0 - pow(max(1.0 - a, 1e-6), max(walkExit(w) - w.t, 0.0) * mmPerT / MVX_REFERENCE_MM);
            acc.rgb += (1.0 - acc.a) * color * shade * a;
            acc.a += (1.0 - acc.a) * a;
            if (acc.a > 0.99)
                break;
        }
        previous = id;
        if (!walkNext(w))
            break;
    }
    cutBefore(acc, ray, ray.tMax);
    if (acc.a <= 0.0)
        discard;
    emitAccumulated(acc, ray, u.eyeTex.xyz, u.extentMm.xyz, ray.origin + ray.dir * (0.5 * (ray.tMin + ray.tMax)));
}
