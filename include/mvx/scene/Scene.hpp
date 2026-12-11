// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cassert>
#include <memory>
#include <string_view>
#include <type_traits>
#include <vector>

#include <mvx/core/Math.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/scene/Components.hpp>
#include <mvx/scene/Entity.hpp>
#include <mvx/scene/SceneChangeSet.hpp>
#include <mvx/scene/Export.hpp>
#include <mvx/scene/detail/SceneData.hpp>

namespace mvx {

/// What happens to children when their parent is destroyed.
enum class DestroyPolicy {
    DestroyDescendants,  ///< default: the whole subtree is destroyed
    ReparentChildren,    ///< children move to the destroyed entity's parent, world transforms preserved
    RejectIfHasChildren, ///< fails with ErrorCode::NotEmpty
};

enum class ReparentMode {
    KeepLocal, ///< local transform unchanged, world transform changes
    KeepWorld, ///< world transform unchanged, local is recomputed (fails on shear)
};

/// The application-side scene: ECS storage (EnTT, internal) + hierarchy +
/// transforms. Thread affinity: a single owning thread (typically the GUI
/// thread); never accessed concurrently, never touched by the render thread —
/// rendering consumes immutable snapshots instead (see docs/threading_model.md).
///
/// Mutation rules: components can only be changed through add/replace/patch/
/// remove or the dedicated methods, all of which record the change. There is
/// no mutable component accessor.
class MVX_SCENE_EXPORT Scene {
public:
    Scene();
    ~Scene();
    Scene(Scene&&) noexcept;
    Scene& operator=(Scene&&) noexcept;
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    // ---- identity ---------------------------------------------------------
    /// The world root entity (always valid, cannot be destroyed or reparented).
    [[nodiscard]] Entity root() const noexcept;
    [[nodiscard]] std::uint32_t id() const noexcept;
    [[nodiscard]] bool isValid(Entity e) const noexcept;
    [[nodiscard]] std::size_t entityCount() const noexcept;

    /// Creates an entity under `parent` (root when null). Returns the null
    /// entity when `parent` is non-null but invalid.
    Entity createEntity(std::string_view name = {}, Entity parent = {});
    [[nodiscard]] Result<void> destroyEntity(Entity e, DestroyPolicy policy = DestroyPolicy::DestroyDescendants);

    // ---- names ------------------------------------------------------------
    [[nodiscard]] std::string_view name(Entity e) const noexcept;
    bool setName(Entity e, std::string_view name);
    /// Linear search; convenience for tools and tests.
    [[nodiscard]] Entity findByName(std::string_view name) const;

    // ---- hierarchy --------------------------------------------------------
    [[nodiscard]] Result<void> setParent(Entity e, Entity parent, ReparentMode mode = ReparentMode::KeepLocal);
    [[nodiscard]] Entity getParent(Entity e) const noexcept;
    [[nodiscard]] std::vector<Entity> getChildren(Entity e) const;
    [[nodiscard]] bool isAncestorOf(Entity ancestor, Entity e) const noexcept;
    /// Checks all hierarchy invariants; used by tests and debug tooling.
    [[nodiscard]] Result<void> validateHierarchy() const;

    /// Calls fn(Entity) for each direct child. fn must not change the hierarchy.
    template<class F>
    void forEachChild(Entity e, F&& fn) const;
    /// Pre-order traversal of the subtree below `e` (excluding `e`).
    template<class F>
    void forEachDescendant(Entity e, F&& fn) const;
    /// Pre-order traversal of visible entities starting at the root, skipping
    /// hidden subtrees. fn(Entity, const Mat4& world).
    template<class F>
    void forEachVisible(F&& fn) const;

    // ---- transforms and visibility ---------------------------------------
    bool setLocalTransform(Entity e, const Transform& t);
    [[nodiscard]] Transform getLocalTransform(Entity e) const noexcept;
    /// World = parentWorld * local, evaluated from the hierarchy (cached when clean).
    [[nodiscard]] Mat4 getWorldTransform(Entity e) const noexcept;
    bool setVisible(Entity e, bool visible);
    /// The entity's own flag.
    [[nodiscard]] bool isVisible(Entity e) const noexcept;
    /// AND of the flag over the entity and all of its ancestors.
    [[nodiscard]] bool isEffectivelyVisible(Entity e) const noexcept;

    // ---- components -------------------------------------------------------
    /// Adds (or replaces) a component. False if `e` is invalid.
    template<class T, class... Args>
    bool addComponent(Entity e, Args&&... args);
    /// Removes a component. False if `e` is invalid or lacks it.
    template<class T>
    bool removeComponent(Entity e);
    template<class T>
    [[nodiscard]] bool hasComponent(Entity e) const noexcept;
    /// Read-only access. Precondition: the entity has the component (non-empty types only).
    template<class T>
    [[nodiscard]] const T& getComponent(Entity e) const;
    template<class T>
    [[nodiscard]] const T* tryGetComponent(Entity e) const noexcept;
    /// Runs fn(T&) on the component and records the change. False if missing.
    template<class T, class F>
    bool patchComponent(Entity e, F&& fn);
    /// Typed iteration over the entities that have all of Ts...; fn(Entity, const Ts&...).
    template<class... Ts, class F>
    void each(F&& fn) const;

    // ---- change tracking --------------------------------------------------
    /// Monotonic; increases with every recorded mutation.
    [[nodiscard]] std::uint64_t version() const noexcept;
    /// Brings cached world transforms up to date and returns (and resets) the
    /// pending change set.
    SceneChangeSet commit();
    /// Updates cached world transforms of dirty subtrees only.
    void updateTransforms();

private:
    [[nodiscard]] const HierarchyComponent& hier(Entity e) const;

    std::unique_ptr<detail::SceneData> d_;
};

// ---------------------------------------------------------------------------
// template implementations

template<class F>
void Scene::forEachChild(Entity e, F&& fn) const
{
    if (!isValid(e))
        return;
    Entity c = hier(e).firstChild;
    while (!c.isNull()) {
        const Entity next = hier(c).nextSibling;
        fn(c);
        c = next;
    }
}

template<class F>
void Scene::forEachDescendant(Entity e, F&& fn) const
{
    if (!isValid(e))
        return;
    std::vector<Entity> stack;
    for (Entity c = hier(e).lastChild; !c.isNull(); c = hier(c).prevSibling)
        stack.push_back(c);
    while (!stack.empty()) {
        const Entity cur = stack.back();
        stack.pop_back();
        fn(cur);
        for (Entity c = hier(cur).lastChild; !c.isNull(); c = hier(c).prevSibling)
            stack.push_back(c);
    }
}

template<class F>
void Scene::forEachVisible(F&& fn) const
{
    struct Item { Entity e; Mat4 parentWorld; };
    std::vector<Item> stack;
    stack.push_back({root(), Mat4{}});
    while (!stack.empty()) {
        const Item it = stack.back();
        stack.pop_back();
        const auto& vis = d_->registry.get<VisibilityComponent>(detail::SceneData::toRaw(it.e));
        if (!vis.visible)
            continue;
        const auto& tc = d_->registry.get<TransformComponent>(detail::SceneData::toRaw(it.e));
        const Mat4 world = tc.worldDirty ? it.parentWorld * tc.local.toMatrix() : tc.world;
        fn(it.e, world);
        for (Entity c = hier(it.e).lastChild; !c.isNull(); c = hier(c).prevSibling)
            stack.push_back({c, world});
    }
}

template<class T, class... Args>
bool Scene::addComponent(Entity e, Args&&... args)
{
    static_assert(!detail::isReservedComponent<T>,
                  "this component is managed by Scene (use setParent / setLocalTransform)");
    if (!d_->isValid(e))
        return false;
    d_->registry.template emplace_or_replace<T>(detail::SceneData::toRaw(e), std::forward<Args>(args)...);
    d_->markChanged(e);
    return true;
}

template<class T>
bool Scene::removeComponent(Entity e)
{
    static_assert(!detail::isReservedComponent<T>, "this component is managed by Scene");
    if (!d_->isValid(e))
        return false;
    if (d_->registry.template remove<T>(detail::SceneData::toRaw(e)) == 0)
        return false;
    d_->markChanged(e);
    return true;
}

template<class T>
bool Scene::hasComponent(Entity e) const noexcept
{
    return d_->isValid(e) && d_->registry.template all_of<T>(detail::SceneData::toRaw(e));
}

template<class T>
const T& Scene::getComponent(Entity e) const
{
    static_assert(!std::is_empty_v<T>, "tag (empty) components have no data; use hasComponent");
    assert(d_->isValid(e) && "getComponent on an invalid entity");
    return d_->registry.template get<T>(detail::SceneData::toRaw(e));
}

template<class T>
const T* Scene::tryGetComponent(Entity e) const noexcept
{
    static_assert(!std::is_empty_v<T>, "tag (empty) components have no data; use hasComponent");
    if (!d_->isValid(e))
        return nullptr;
    return d_->registry.template try_get<T>(detail::SceneData::toRaw(e));
}

template<class T, class F>
bool Scene::patchComponent(Entity e, F&& fn)
{
    static_assert(!detail::isReservedComponent<T>, "this component is managed by Scene");
    static_assert(!std::is_empty_v<T>, "tag (empty) components have no data to patch");
    if (!d_->isValid(e) || !d_->registry.template all_of<T>(detail::SceneData::toRaw(e)))
        return false;
    d_->registry.template patch<T>(detail::SceneData::toRaw(e), std::forward<F>(fn));
    d_->markChanged(e);
    return true;
}

template<class... Ts, class F>
void Scene::each(F&& fn) const
{
    static_assert((!std::is_empty_v<Ts> && ...), "each<> iterates data components; tags are not supported");
    const auto& reg = d_->registry;
    reg.template view<const Ts...>().each([&](entt::entity raw, const Ts&... c) { fn(d_->toEntity(raw), c...); });
}

} // namespace mvx
