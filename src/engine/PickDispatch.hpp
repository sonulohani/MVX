// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <functional>
#include <vector>

#include <mvx/engine/Engine.hpp>

namespace mvx {

/// Records the pick of one query: the mesh picker and every renderer whose pickTargets() the query includes.
/// `done` runs once, when all of them have answered, with the merged, ordered hits.
[[nodiscard]] Result<void> recordPick(MeshPicker& meshPicker, RendererRegistry& renderers, GraphicsContext& graphics,
                                      GpuMeshCache& meshes, const SceneRenderData& snapshot, const RenderView& view,
                                      Point pixel, const PickQuery& query, rhi::CommandBuffer* cb,
                                      std::function<void(PickAnswer)> done);

} // namespace mvx
