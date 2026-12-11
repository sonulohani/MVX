#pragma once

#include <memory>

#include <mvx/rendering/SceneSnapshot.hpp>

namespace mvx {

/// Render-side scene: the snapshot currently being rendered. Owned by the
/// render-owning thread; renderers only ever see it as `const RenderScene&`.
/// It never refers to the application's mutable Scene.
class RenderScene {
public:
    void apply(std::shared_ptr<const SceneSnapshot> snapshot) { m_snapshot = std::move(snapshot); }
    [[nodiscard]] bool hasSnapshot() const noexcept { return m_snapshot != nullptr; }
    [[nodiscard]] const SceneSnapshot& snapshot() const noexcept { return *m_snapshot; }
    [[nodiscard]] const std::shared_ptr<const SceneSnapshot>& snapshotPtr() const noexcept { return m_snapshot; }

    [[nodiscard]] const std::vector<MeshItem>& meshes() const { return m_snapshot->meshes; }
    [[nodiscard]] const std::vector<LightItem>& lights() const { return m_snapshot->lights; }
    [[nodiscard]] const std::vector<CameraItem>& cameras() const { return m_snapshot->cameras; }
    template<class Item>
    [[nodiscard]] const std::vector<Item>& items() const
    {
        return m_snapshot->items<Item>();
    }

private:
    std::shared_ptr<const SceneSnapshot> m_snapshot = std::make_shared<const SceneSnapshot>();
};

} // namespace mvx
