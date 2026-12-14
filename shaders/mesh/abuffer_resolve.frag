// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#version 450
#extension GL_GOOGLE_include_directive : require

// A-buffer resolve: gathers the pixel's surface and contributor lists, sorts the nearest fragments by depth,
// composites each MSAA sample back to front with the fragments that cover it and writes the average (premultiplied,
// blended with One / OneMinusSrcAlpha over the view). Empties both lists for the next frame.

#include "abuffer.glsl"

layout(location = 0) out vec4 fragColor;

#define MAX_FRAGMENTS 32   // ABufferTargets::kMaxSortedFragments

void main()
{
    uint pixel = abPixelIndex();
    uint lists[2];
    lists[0] = abHeads[pixel];
    lists[1] = abHeads[pixel + abPixels];
    abHeads[pixel] = MVX_AB_EMPTY;
    abHeads[pixel + abPixels] = MVX_AB_EMPTY;

    // keys: depth << 8 | coverage, ascending = front to back; ties keep the coverage order (irrelevant)
    uint key[MAX_FRAGMENTS];
    uint index[MAX_FRAGMENTS];
    int n = 0;
    bool truncated = false;
    for (int l = 0; l < 2; ++l) {
        uint i = lists[l];
        for (int guard = 0; i != MVX_AB_EMPTY && i < abCapacity && guard < 65536; ++guard) {
            uvec4 node = abNodes[i];
            uint k = node.z;
            int j;
            if (n < MAX_FRAGMENTS) {
                j = n++;
            } else {
                truncated = true;
                if ((k >> 8) >= (key[MAX_FRAGMENTS - 1] >> 8)) {
                    i = node.w;
                    continue;   // farther than every kept fragment
                }
                j = MAX_FRAGMENTS - 1;   // replaces the farthest
            }
            while (j > 0 && (key[j - 1] >> 8) > (k >> 8)) {
                key[j] = key[j - 1];
                index[j] = index[j - 1];
                --j;
            }
            key[j] = k;
            index[j] = i;
            i = node.w;
        }
    }
    if (truncated)
        atomicAdd(abTruncated, 1u);
    if (n == 0)
        discard;

    uint samples = clamp(abSamples, 1u, 8u);
    vec4 sum = vec4(0.0);
    for (uint s = 0u; s < samples; ++s) {
        uint bit = 1u << s;
        vec4 acc = vec4(0.0);
        for (int f = n - 1; f >= 0; --f) {
            if ((key[f] & bit) == 0u)
                continue;
            vec4 c = abNodeColor(abNodes[index[f]]);
            acc = c + acc * (1.0 - c.a);
        }
        sum += acc;
    }
    fragColor = sum / float(samples);
}
