// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <functional>
#include <memory>
#include <optional>

#include <mvx/core/Geometry2D.hpp>
#include <mvx/core/Geometry2D.hpp>

#include <mvx/core/Math.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/rendering/Export.hpp>
#include <mvx/rendering/GpuMeshCache.hpp>
#include <mvx/rendering/RenderView.hpp>

namespace mvx {

/// What a pick found: the entity and the exact world-space point on its surface.
struct PickHit {
    Entity entity;
    Vec3 position; ///< world space, taken from the rasterized fragment at the pixel centre
};

/// GPU picking: renders every MeshItem of a snapshot into a 1x1 RGBA32F target
/// through a projection cropped to the queried pixel. The fragment shader writes
/// the world position (rgb) and the item's id (a); one readback returns both, so
/// the hit point comes from the GPU depth test, never from a CPU ray cast. Respects the view's layer mask, clip planes, back-face
/// culling and depth, so the answer is the entity you see at that pixel.
///
/// Every MeshItem is pickable, including ones routed to custom renderers;
/// fully transparent items (opacity 0) are skipped and wireframe items pick as solids.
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

    /// Records the pick pass and the readback into `cb` (a frame the caller owns,
    /// outside any render pass). `view` must describe the full viewport the pixel
    /// refers to (origin top-left). `done` runs when the frame completes.
    [[nodiscard]] Result<void> record(GpuMeshCache& meshes, const SceneRenderData& snapshot, const RenderView& view,
                                      Point pixel, rhi::CommandBuffer* cb, Callback done);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace mvx
