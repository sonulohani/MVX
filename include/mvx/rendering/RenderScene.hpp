// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>

#include <mvx/rendering/SceneRenderData.hpp>

namespace mvx {

/// Render-side scene: the snapshot currently being rendered. Owned by the
/// render-owning thread; renderers only ever see it as `const RenderScene&`.
/// It never refers to the application's mutable Scene.
class RenderScene {
public:
    void apply(std::shared_ptr<const SceneRenderData> snapshot) { m_snapshot = std::move(snapshot); }
    [[nodiscard]] bool hasSnapshot() const noexcept { return m_snapshot != nullptr; }
    [[nodiscard]] const SceneRenderData& snapshot() const noexcept { return *m_snapshot; }
    [[nodiscard]] const std::shared_ptr<const SceneRenderData>& snapshotPtr() const noexcept { return m_snapshot; }

    [[nodiscard]] const std::vector<MeshItem>& meshes() const { return m_snapshot->meshes; }
    [[nodiscard]] const std::vector<LightItem>& lights() const { return m_snapshot->lights; }
    [[nodiscard]] const std::vector<CameraItem>& cameras() const { return m_snapshot->cameras; }
    template<class Item>
    [[nodiscard]] const std::vector<Item>& items() const
    {
        return m_snapshot->items<Item>();
    }

private:
    std::shared_ptr<const SceneRenderData> m_snapshot = std::make_shared<const SceneRenderData>();
};

} // namespace mvx
