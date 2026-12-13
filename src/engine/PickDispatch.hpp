// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <mvx/rendering/MeshPicker.hpp>
#include <mvx/rendering/Renderer.hpp>

namespace mvx {

/// Records a pick into `cb`: the mesh picker plus IRenderer::pick() of every registered renderer. `done` runs once,
/// after the last readback completed, with the hit nearest to the camera (ties go to the mesh picker, as in
/// rendering, where ordinary opaque meshes are drawn first and the depth test is `Less`).
[[nodiscard]] Result<void> recordPick(MeshPicker& meshPicker, RendererRegistry& renderers, GraphicsContext& graphics,
                                      GpuMeshCache& meshes, const SceneRenderData& snapshot, const RenderView& view,
                                      Point pixel, rhi::CommandBuffer* cb, MeshPicker::Callback done);

} // namespace mvx
