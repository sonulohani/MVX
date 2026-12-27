// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "PickDispatch.hpp"

#include <algorithm>
#include <memory>

namespace mvx {

namespace {

struct Gather {
    int pending = 0;
    PickAnswer answer;
    std::uint32_t maxHits = 1;
    Mat4 viewMatrix;
    Vec3 eye;
    bool orthographic = false;
    std::function<void(PickAnswer)> done;
    std::vector<std::function<void(std::vector<PickHit>&)>> postProcessors;
    std::string unsupported;
};

void deliver(const std::shared_ptr<Gather>& g, std::vector<PickHit> hits, bool failed)
{
    for (PickHit& h : hits) {
        h.distance = g->orthographic ? -transformPoint(g->viewMatrix, h.position).z : length(h.position - g->eye);
        g->answer.hits.push_back(std::move(h));
    }
    g->answer.failed = g->answer.failed || failed;
    if (--g->pending != 0)
        return;
    std::stable_sort(g->answer.hits.begin(), g->answer.hits.end(), pickHitBefore);
    if (g->answer.hits.size() > g->maxHits)
        g->answer.hits.resize(g->maxHits);
    for (const auto& process : g->postProcessors)
        process(g->answer.hits);
    if (!g->unsupported.empty()) {
        g->answer.failed = true;
        g->answer.error = std::move(g->unsupported);
    }
    auto done = std::move(g->done);
    done(std::move(g->answer));
}

} // namespace

Result<void> recordPick(MeshPicker& meshPicker, RendererRegistry& renderers, GraphicsContext& graphics,
                        GpuMeshCache& meshes, const SceneRenderData& snapshot, const RenderView& view, Point pixel,
                        const PickQuery& query, rhi::CommandBuffer* cb, std::function<void(PickAnswer)> done)
{
    auto gather = std::make_shared<Gather>();
    gather->viewMatrix = view.viewMatrix;
    gather->eye = view.cameraPosition;
    gather->orthographic = view.projection.at(3, 3) == 1.0;
    gather->maxHits = std::clamp<std::uint32_t>(query.maxHits, 1u, kMaxPickHits);
    gather->done = std::move(done);
    gather->pending = 1;  // released at the end, so that synchronous answers cannot complete the query early

    // Renderers first: they only record, so a failure of the mesh picker afterwards leaves a consistent count.
    const RendererPickRequest request{graphics, meshes, snapshot, view, pixel, cb, query, &gather->unsupported};
    for (std::size_t i = 0; i < renderers.size(); ++i) {
        IRenderer* renderer = renderers.at(i);
        if (auto process = renderer->pickPostProcessor(request))
            gather->postProcessors.push_back(std::move(process));
        if (!any(renderer->pickTargets() & query.targets))
            continue;
        ++gather->pending;
        if (!renderer->pickHits(request, [gather](std::vector<PickHit> h) { deliver(gather, std::move(h), false); }))
            --gather->pending;
    }
    Result<void> recorded;
    if (any(query.targets & PickTargets::Meshes)) {
        ++gather->pending;
        recorded = meshPicker.recordHits(meshes, snapshot, view, pixel, query, cb,
                                         [gather](std::vector<PickHit> h, bool failed) {
                                             deliver(gather, std::move(h), failed);
                                         });
        if (!recorded)
            deliver(gather, {}, true); // nothing will report for the mesh picker
    }
    deliver(gather, {}, false);
    return recorded;
}

} // namespace mvx
