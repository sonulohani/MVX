// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/scene/Scene.hpp>

#include <algorithm>
#include <atomic>
#include <string>

namespace mvx {

using detail::SceneData;

namespace {

std::atomic<std::uint32_t> g_nextSceneId{1};

HierarchyComponent& hierRef(SceneData& d, Entity e) { return d.registry.get<HierarchyComponent>(SceneData::toRaw(e)); }
TransformComponent& xformRef(SceneData& d, Entity e) { return d.registry.get<TransformComponent>(SceneData::toRaw(e)); }

void link(SceneData& d, Entity child, Entity parent)
{
    auto& h = hierRef(d, child);
    auto& p = hierRef(d, parent);
    h.parent = parent;
    h.prevSibling = p.lastChild;
    h.nextSibling = {};
    if (!p.lastChild.isNull())
        hierRef(d, p.lastChild).nextSibling = child;
    else
        p.firstChild = child;
    p.lastChild = child;
}

void unlink(SceneData& d, Entity child)
{
    auto& h = hierRef(d, child);
    if (h.parent.isNull())
        return;
    auto& p = hierRef(d, h.parent);
    if (h.prevSibling.isNull())
        p.firstChild = h.nextSibling;
    else
        hierRef(d, h.prevSibling).nextSibling = h.nextSibling;
    if (h.nextSibling.isNull())
        p.lastChild = h.prevSibling;
    else
        hierRef(d, h.nextSibling).prevSibling = h.prevSibling;
    h.parent = h.prevSibling = h.nextSibling = {};
}

/// Marks `e` and its whole subtree world-dirty. Invariant relied upon:
/// a dirty node implies every descendant is dirty, so we can stop at dirty nodes.
void markWorldDirty(SceneData& d, Entity e)
{
    auto& t = xformRef(d, e);
    if (t.worldDirty)
        return;
    t.worldDirty = true;
    d.dirtyRoots.push_back(SceneData::toRaw(e));
    std::vector<Entity> stack{hierRef(d, e).firstChild};
    while (!stack.empty()) {
        Entity c = stack.back();
        stack.pop_back();
        for (; !c.isNull(); c = hierRef(d, c).nextSibling) {
            auto& ct = xformRef(d, c);
            if (!ct.worldDirty) {
                ct.worldDirty = true;
                const Entity fc = hierRef(d, c).firstChild;
                if (!fc.isNull())
                    stack.push_back(fc);
            }
        }
    }
}

Mat4 computeWorld(const SceneData& d, Entity e)
{
    std::vector<Entity> chain;
    for (Entity c = e; !c.isNull(); c = d.registry.get<HierarchyComponent>(SceneData::toRaw(c)).parent)
        chain.push_back(c);
    Mat4 world;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it)
        world = world * d.registry.get<TransformComponent>(SceneData::toRaw(*it)).local.toMatrix();
    return world;
}

void updateSubtree(SceneData& d, Entity e, const Mat4& parentWorld)
{
    struct Item { Entity e; Mat4 parentWorld; };
    std::vector<Item> stack{{e, parentWorld}};
    while (!stack.empty()) {
        const Item it = stack.back();
        stack.pop_back();
        auto& t = xformRef(d, it.e);
        t.world = it.parentWorld * t.local.toMatrix();
        t.worldDirty = false;
        for (Entity c = hierRef(d, it.e).firstChild; !c.isNull(); c = hierRef(d, c).nextSibling)
            if (xformRef(d, c).worldDirty)
                stack.push_back({c, t.world});
    }
}

void ensureClean(SceneData& d, Entity e)
{
    if (!xformRef(d, e).worldDirty)
        return;
    Mat4 parentWorld;
    const Entity parent = hierRef(d, e).parent;
    if (!parent.isNull()) {
        ensureClean(d, parent);
        parentWorld = xformRef(d, parent).world;
    }
    updateSubtree(d, e, parentWorld);
}

void recordDestroyed(SceneData& d, Entity e)
{
    ++d.version;
    const bool wasCreatedInWindow = d.pendingCreated.erase(e.id) > 0;
    if (wasCreatedInWindow) {
        std::erase(d.pending.created, e);
        return;
    }
    if (d.pendingChanged.erase(e.id) > 0)
        std::erase(d.pending.changed, e);
    d.pending.destroyed.push_back(e);
}

} // namespace

Scene::Scene() : d_(std::make_unique<SceneData>())
{
    d_->sceneId = g_nextSceneId.fetch_add(1);
    auto& reg = d_->registry;
    d_->root = reg.create();
    reg.emplace<NameComponent>(d_->root, NameComponent{"World"});
    reg.emplace<HierarchyComponent>(d_->root);
    reg.emplace<TransformComponent>(d_->root);
    reg.emplace<VisibilityComponent>(d_->root);
    d_->dirtyRoots.push_back(d_->root);
}

Scene::~Scene() = default;
Scene::Scene(Scene&&) noexcept = default;
Scene& Scene::operator=(Scene&&) noexcept = default;

Entity Scene::root() const noexcept { return d_->toEntity(d_->root); }
std::uint32_t Scene::id() const noexcept { return d_->sceneId; }
bool Scene::isValid(Entity e) const noexcept { return d_->isValid(e); }
std::size_t Scene::entityCount() const noexcept { return d_->registry.storage<entt::entity>().free_list(); }

const HierarchyComponent& Scene::hier(Entity e) const
{
    return d_->registry.get<HierarchyComponent>(SceneData::toRaw(e));
}

Entity Scene::createEntity(std::string_view name, Entity parent)
{
    const Entity p = parent.isNull() ? root() : parent;
    if (!d_->isValid(p))
        return {};
    auto& reg = d_->registry;
    const entt::entity raw = reg.create();
    const Entity e = d_->toEntity(raw);
    reg.emplace<NameComponent>(raw, NameComponent{std::string(name)});
    reg.emplace<HierarchyComponent>(raw);
    reg.emplace<TransformComponent>(raw);
    reg.emplace<VisibilityComponent>(raw);
    link(*d_, e, p);
    d_->dirtyRoots.push_back(raw);
    ++d_->version;
    d_->pendingCreated.insert(e.id);
    d_->pending.created.push_back(e);
    return e;
}

Result<void> Scene::destroyEntity(Entity e, DestroyPolicy policy)
{
    if (!d_->isValid(e))
        return makeError(ErrorCode::InvalidEntity, "destroyEntity: invalid or foreign entity");
    if (e == root())
        return makeError(ErrorCode::HierarchyViolation, "the world root cannot be destroyed");

    const Entity parent = hier(e).parent;
    std::vector<Entity> toDestroy;

    switch (policy) {
    case DestroyPolicy::RejectIfHasChildren:
        if (!hier(e).firstChild.isNull())
            return makeError(ErrorCode::NotEmpty, "entity still has children");
        break;
    case DestroyPolicy::ReparentChildren: {
        // Validate every child first so a failure leaves the scene untouched.
        const Mat4 parentWorld = getWorldTransform(parent);
        const auto invParent = inverse(parentWorld);
        if (!invParent)
            return makeError(ErrorCode::InvalidArgument, "parent transform is not invertible");
        std::vector<std::pair<Entity, Transform>> moves;
        for (Entity c = hier(e).firstChild; !c.isNull(); c = hier(c).nextSibling) {
            const auto local = decompose(*invParent * getWorldTransform(c));
            if (!local)
                return makeError(ErrorCode::InvalidArgument,
                                 "cannot preserve a child's world transform (shear) while reparenting");
            moves.emplace_back(c, *local);
        }
        for (auto& [c, local] : moves) {
            unlink(*d_, c);
            link(*d_, c, parent);
            xformRef(*d_, c).local = local;
            ++xformRef(*d_, c).version;
            xformRef(*d_, c).worldDirty = false; // force the mark below to take effect
            markWorldDirty(*d_, c);
            d_->markChanged(c);
        }
        break;
    }
    case DestroyPolicy::DestroyDescendants:
        forEachDescendant(e, [&](Entity c) { toDestroy.push_back(c); });
        break;
    }

    unlink(*d_, e);
    toDestroy.push_back(e);
    for (auto it = toDestroy.rbegin(); it != toDestroy.rend(); ++it) {
        recordDestroyed(*d_, *it);
        d_->registry.destroy(SceneData::toRaw(*it));
    }
    return {};
}

std::string_view Scene::name(Entity e) const noexcept
{
    if (!d_->isValid(e))
        return {};
    return d_->registry.get<NameComponent>(SceneData::toRaw(e)).name;
}

bool Scene::setName(Entity e, std::string_view name)
{
    if (!d_->isValid(e))
        return false;
    d_->registry.get<NameComponent>(SceneData::toRaw(e)).name = std::string(name);
    d_->markChanged(e);
    return true;
}

Entity Scene::findByName(std::string_view name) const
{
    Entity found;
    d_->registry.view<const NameComponent>().each([&](entt::entity raw, const NameComponent& n) {
        if (found.isNull() && n.name == name)
            found = d_->toEntity(raw);
    });
    return found;
}

Entity Scene::getParent(Entity e) const noexcept
{
    return d_->isValid(e) ? hier(e).parent : Entity{};
}

std::vector<Entity> Scene::getChildren(Entity e) const
{
    std::vector<Entity> out;
    forEachChild(e, [&](Entity c) { out.push_back(c); });
    return out;
}

bool Scene::isAncestorOf(Entity ancestor, Entity e) const noexcept
{
    if (!d_->isValid(ancestor) || !d_->isValid(e))
        return false;
    for (Entity p = hier(e).parent; !p.isNull(); p = hier(p).parent)
        if (p == ancestor)
            return true;
    return false;
}

Result<void> Scene::setParent(Entity e, Entity parent, ReparentMode mode)
{
    if (!d_->isValid(e))
        return makeError(ErrorCode::InvalidEntity, "setParent: invalid or foreign entity");
    if (!d_->isValid(parent))
        return makeError(ErrorCode::InvalidEntity, "setParent: invalid or foreign parent");
    if (e == root())
        return makeError(ErrorCode::HierarchyViolation, "the world root cannot be reparented");
    if (e == parent || isAncestorOf(e, parent))
        return makeError(ErrorCode::HierarchyViolation, "reparenting would create a cycle");
    if (hier(e).parent == parent)
        return {};

    std::optional<Transform> newLocal;
    if (mode == ReparentMode::KeepWorld) {
        const auto invParent = inverse(getWorldTransform(parent));
        if (!invParent)
            return makeError(ErrorCode::InvalidArgument, "new parent transform is not invertible");
        newLocal = decompose(*invParent * getWorldTransform(e));
        if (!newLocal)
            return makeError(ErrorCode::InvalidArgument,
                             "cannot preserve the world transform: it would require shear");
    }

    unlink(*d_, e);
    link(*d_, e, parent);
    if (newLocal) {
        xformRef(*d_, e).local = *newLocal;
        ++xformRef(*d_, e).version;
    }
    xformRef(*d_, e).worldDirty = false; // ensure the new parent's state is propagated
    markWorldDirty(*d_, e);
    d_->markChanged(e);
    return {};
}

bool Scene::setLocalTransform(Entity e, const Transform& t)
{
    if (!d_->isValid(e))
        return false;
    auto& x = xformRef(*d_, e);
    if (x.local == t)
        return true;
    x.local = t;
    ++x.version;
    markWorldDirty(*d_, e);
    d_->markChanged(e);
    return true;
}

Transform Scene::getLocalTransform(Entity e) const noexcept
{
    return d_->isValid(e) ? d_->registry.get<TransformComponent>(SceneData::toRaw(e)).local : Transform{};
}

Mat4 Scene::getWorldTransform(Entity e) const noexcept
{
    if (!d_->isValid(e))
        return Mat4{};
    const auto& t = d_->registry.get<TransformComponent>(SceneData::toRaw(e));
    return t.worldDirty ? computeWorld(*d_, e) : t.world;
}

bool Scene::setVisible(Entity e, bool visible)
{
    if (!d_->isValid(e))
        return false;
    auto& v = d_->registry.get<VisibilityComponent>(SceneData::toRaw(e));
    if (v.visible == visible)
        return true;
    v.visible = visible;
    d_->markChanged(e);
    return true;
}

bool Scene::isVisible(Entity e) const noexcept
{
    return d_->isValid(e) && d_->registry.get<VisibilityComponent>(SceneData::toRaw(e)).visible;
}

bool Scene::isEffectivelyVisible(Entity e) const noexcept
{
    if (!d_->isValid(e))
        return false;
    for (Entity c = e; !c.isNull(); c = hier(c).parent)
        if (!d_->registry.get<VisibilityComponent>(SceneData::toRaw(c)).visible)
            return false;
    return true;
}

std::uint64_t Scene::version() const noexcept { return d_->version; }

void Scene::updateTransforms()
{
    auto roots = std::move(d_->dirtyRoots);
    d_->dirtyRoots.clear();
    for (entt::entity r : roots)
        if (d_->registry.valid(r))
            ensureClean(*d_, d_->toEntity(r));
}

SceneChangeSet Scene::commit()
{
    updateTransforms();
    SceneChangeSet cs = std::move(d_->pending);
    d_->pending = {};
    d_->pendingCreated.clear();
    d_->pendingChanged.clear();
    cs.fromVersion = d_->lastCommitVersion;
    cs.toVersion = d_->version;
    d_->lastCommitVersion = d_->version;
    return cs;
}

Result<void> Scene::validateHierarchy() const
{
    const auto& reg = d_->registry;
    std::size_t total = 0;
    Result<void> failure;
    reg.view<const HierarchyComponent>().each([&](entt::entity raw, const HierarchyComponent& h) {
        ++total;
        if (!failure)
            return;
        const Entity e = d_->toEntity(raw);
        if (e == root()) {
            if (!h.parent.isNull())
                failure = makeError(ErrorCode::HierarchyViolation, "root has a parent");
            return;
        }
        if (!d_->isValid(h.parent)) {
            failure = makeError(ErrorCode::HierarchyViolation, "entity without a valid parent");
            return;
        }
        // child list consistency
        Entity prev;
        bool found = false;
        for (Entity c = hier(h.parent).firstChild; !c.isNull(); c = hier(c).nextSibling) {
            if (hier(c).prevSibling != prev) {
                failure = makeError(ErrorCode::HierarchyViolation, "broken sibling back-link");
                return;
            }
            if (c == e)
                found = true;
            prev = c;
        }
        if (!found)
            failure = makeError(ErrorCode::HierarchyViolation, "entity missing from its parent's child list");
        else if (hier(h.parent).lastChild != prev)
            failure = makeError(ErrorCode::HierarchyViolation, "parent's lastChild is wrong");
    });
    if (!failure)
        return failure;
    // reachability: the traversal from the root must see every entity (no cycles, no orphans)
    std::size_t reached = 1;
    forEachDescendant(root(), [&](Entity) { ++reached; });
    if (reached != total)
        return makeError(ErrorCode::HierarchyViolation, "entities unreachable from the root");
    return {};
}

} // namespace mvx
