// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include <mvx/core/Geometry2D.hpp>

#include <mvx/core/Math.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/rendering/Export.hpp>
#include <mvx/rendering/GpuMeshCache.hpp>
#include <mvx/rendering/PickTypes.hpp>
#include <mvx/rendering/RenderView.hpp>

namespace mvx {

/// GPU picking of meshes: renders the MeshItems of a snapshot through a projection cropped to the queried pixel
/// into integer (entity, triangle, vertex) and floating point (position, normal, barycentrics) attachments, so the
/// hit, its triangle and coordinates come from the GPU depth test without any CPU ray cast or triangle search.
/// Respects the view's layer mask, clip planes, back-face culling and depth, so the answer is the entity you see
/// at that pixel. Vertices are pulled from the mesh buffers in the vertex shader, which needs core Vulkan only.
///
/// Every MeshItem is pickable, including ones routed to custom renderers;
/// fully transparent items (opacity 0) are skipped and wireframe items pick as solids. Meshes drawn without depth
/// test are reported in PickPriority::Overlay.
class MVX_RENDERING_EXPORT MeshPicker {
public:
    MeshPicker();
    ~MeshPicker();
    MeshPicker(const MeshPicker&) = delete;
    MeshPicker& operator=(const MeshPicker&) = delete;

    [[nodiscard]] Result<void> initialize(GraphicsContext& graphics);
    void release();
    [[nodiscard]] bool isInitialized() const noexcept;

    using Callback = std::function<void(std::optional<PickHit>)>;
    /// `failed`: the readback did not happen (device lost); `hits` is then empty.
    using HitsCallback = std::function<void(std::vector<PickHit> hits, bool failed)>;

    /// Records the pick pass and the readback into `cb` (a frame the caller owns,
    /// outside any render pass). `view` must describe the full viewport the pixel
    /// refers to (origin top-left). `done` runs when the frame completes.
    [[nodiscard]] Result<void> record(GpuMeshCache& meshes, const SceneRenderData& snapshot, const RenderView& view,
                                      Point pixel, rhi::CommandBuffer* cb, Callback done);

    /// Like record(), with the query's transparency policy and up to query.maxHits hits (one per entity), nearest
    /// first within each PickPriority.
    [[nodiscard]] Result<void> recordHits(GpuMeshCache& meshes, const SceneRenderData& snapshot, const RenderView& view,
                                          Point pixel, const PickQuery& query, rhi::CommandBuffer* cb, HitsCallback done);

    /// GPU memory held by the picker's targets and buffers.
    [[nodiscard]] std::uint64_t memoryBytes() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace mvx
