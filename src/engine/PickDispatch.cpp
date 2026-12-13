// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "PickDispatch.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

namespace mvx {

namespace {

struct Gather {
    int pending = 0;
    std::optional<PickHit> mesh, renderer;   // the mesh picker's hit, and the nearest hit of the renderers
    double rendererDepth = 0.0;
    Mat4 viewMatrix;
    MeshPicker::Callback done;
};

/// Distance of the point in front of the camera (view-space depth).
double viewDepthOf(const Mat4& view, const Vec3& p) { return -transformPoint(view, p).z; }

void deliver(const std::shared_ptr<Gather>& g, std::optional<PickHit> hit, bool fromMeshPicker)
{
    if (hit) {
        if (fromMeshPicker) {
            g->mesh = hit;
        } else {
            const double depth = viewDepthOf(g->viewMatrix, hit->position);
            if (!g->renderer || depth < g->rendererDepth) {
                g->renderer = hit;
                g->rendererDepth = depth;
            }
        }
    }
    if (--g->pending != 0)
        return;
    std::optional<PickHit> best = g->mesh;
    if (g->renderer) {
        // The mesh is drawn first and the depth test is Less: a renderer hit must be clearly nearer to win.
        const double meshDepth = g->mesh ? viewDepthOf(g->viewMatrix, g->mesh->position) : 0.0;
        if (!g->mesh || g->rendererDepth < meshDepth - std::max(1e-4, 1e-6 * std::abs(meshDepth)))
            best = g->renderer;
    }
    auto done = std::move(g->done);
    done(std::move(best));
}

} // namespace

Result<void> recordPick(MeshPicker& meshPicker, RendererRegistry& renderers, GraphicsContext& graphics,
                        GpuMeshCache& meshes, const SceneRenderData& snapshot, const RenderView& view, Point pixel,
                        rhi::CommandBuffer* cb, MeshPicker::Callback done)
{
    auto gather = std::make_shared<Gather>();
    gather->viewMatrix = view.viewMatrix;
    gather->done = std::move(done);
    gather->pending = 1;  // the mesh picker; released below even when it completes synchronously (outside the viewport)

    // Renderers first: they only record, so a failure of the mesh picker afterwards leaves a consistent count.
    const RendererPickRequest request{graphics, meshes, snapshot, view, pixel, cb};
    for (std::size_t i = 0; i < renderers.size(); ++i) {
        ++gather->pending;
        if (!renderers.at(i)->pick(request, [gather](std::optional<PickHit> h) {
                deliver(gather, h, false);
            }))
            --gather->pending;
    }
    auto recorded = meshPicker.record(meshes, snapshot, view, pixel, cb,
                                      [gather](std::optional<PickHit> h) { deliver(gather, h, true); });
    if (!recorded) {
        // Nothing will report for the mesh picker; the renderers' answers are still delivered when they complete.
        deliver(gather, std::nullopt, true);
        return recorded;
    }
    return {};
}

} // namespace mvx
