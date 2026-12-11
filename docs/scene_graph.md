# Scene graph

The scene graph is a *view* of the ECS: entities that carry a
`HierarchyComponent` and `TransformComponent` are nodes. Every entity created
through `Scene::createEntity` gets both and is attached below the world root.

```mermaid
classDiagram
    class Scene {
      +root() Entity
      +createEntity(name, parent) Entity
      +destroyEntity(e, DestroyPolicy) Result
      +setParent(e, parent, ReparentMode) Result
      +getParent(e) Entity
      +getChildren(e) vector~Entity~
      +setLocalTransform(e, Transform)
      +getWorldTransform(e) Mat4d
      +commit() SceneChangeSet
    }
    class HierarchyComponent {
      +parent Entity
      +firstChild Entity
      +prevSibling Entity
      +nextSibling Entity
    }
    class TransformComponent {
      +local Transform
      +world Mat4d
      +version uint64
      +worldDirty bool
    }
    Scene o-- HierarchyComponent : read-only access
    Scene o-- TransformComponent : read-only access
```

## Hierarchy representation

Evaluated: (a) `std::vector<Entity> children` per node, (b) intrusive
`parent/firstChild/prevSibling/nextSibling`, (c) flat depth-sorted array.
Chosen **(b)**: O(1) attach/detach, no per-node heap allocation, trivially
copyable component, children are iterated without allocation. Cost: indexed
child access is O(n) (not needed). (c) is the cache-friendliest for transform
updates but makes reparenting expensive; revisit only if profiling asks for it.

Invariants (checked by `Scene::validateHierarchy()` and the tests):

1. Exactly one root, it has no parent and cannot be destroyed or moved.
2. Every other live entity has exactly one live parent.
3. Sibling lists are consistent doubly linked lists; `firstChild.prev == null`.
4. No cycles.

`HierarchyComponent` is **reserved**: `addComponent/removeComponent` reject it
at compile time and `getComponent` only returns `const&`. All mutation goes
through `setParent`, `createEntity`, `destroyEntity`.

## Reparenting

`setParent(e, p, ReparentMode::KeepLocal | KeepWorld)`

* rejects: invalid/foreign entities, moving the root, `p` inside the subtree of
  `e` (cycle detection walks `p`'s ancestors).
* `KeepLocal`: local transform untouched, world changes.
* `KeepWorld`: `local = inverse(parentWorld) * oldWorld`. The matrix is
  decomposed back to TRS; if it contains shear (non-uniform scale under a
  rotated parent) the call fails with `ErrorCode::InvalidArgument` instead of
  silently losing information.

## Destruction policies

`DestroyPolicy::DestroyDescendants` (default), `ReparentChildren` (children
move to the destroyed entity's parent, world transform preserved),
`RejectIfHasChildren` (returns an error).

## Transform propagation

```mermaid
sequenceDiagram
    participant App
    participant Scene
    participant Sub as Subtree
    App->>Scene: setLocalTransform(parent, T)
    Scene->>Scene: local = T; version++
    Scene->>Sub: mark worldDirty (stops at already-dirty nodes)
    App->>Scene: getWorldTransform(child)
    alt child clean
      Scene-->>App: cached world
    else child dirty
      Scene->>Scene: world = parentWorld * local (recursing upwards)
      Scene-->>App: matrix (const call, nothing cached)
    end
    App->>Scene: commit()
    Scene->>Sub: top-down update of dirty nodes, clear flags
```

`world(child) = world(parent) * local(child)` (column-vector convention, see
[medical_coordinates.md](medical_coordinates.md)). Invariant used for the early
stop: *a dirty node implies all its descendants are dirty*. Only affected
subtrees are touched.

Transforms are double precision (`Transform` = translation, unit quaternion,
scale). Conversion to `float` happens during extraction.

## Visibility

`VisibilityComponent::visible` is local. Effective visibility is the AND over
the ancestor chain and is computed during the top-down extraction walk, so
hiding a parent hides the subtree without touching descendants.

## Scene queries

* `forEachChild`, `forEachDescendant` (pre-order), `getChildren`.
* `each<A, B>(fn)` typed iteration over component combinations (const access).
* `findByName(name)` (linear; convenience).
