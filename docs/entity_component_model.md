# Entity-component model

```mermaid
classDiagram
    class Entity {
      +uint32 id  // EnTT id + version bits
      +uint32 scene // owning scene tag
      +isNull() bool
    }
    class Scene {
      +addComponent~T~(e, args...) T&
      +removeComponent~T~(e) bool
      +hasComponent~T~(e) bool
      +getComponent~T~(e) const T&
      +tryGetComponent~T~(e) const T*
      +patchComponent~T~(e, fn)
      +each~Ts...~(fn)
    }
    class SceneData {
      <<detail>>
      entt::registry
      change tracking
    }
    Scene *-- SceneData
    Scene ..> Entity
```

## Entity

`mvx::Entity` is an MVX-owned 8-byte value: the raw EnTT entity (index +
version) and a process-unique *scene tag*. EnTT versions give stale-handle
detection (`Scene::isValid` is false after destruction, even when the index is
recycled); the scene tag gives ownership validation (a handle from another
`Scene` is invalid). Entities are trivially copyable, comparable and hashable.
`Entity{}` is the null entity.

## Components are data

Built-in: `NameComponent`, `HierarchyComponent` (reserved),
`TransformComponent` (reserved), `VisibilityComponent`, `MeshComponent`,
`MaterialComponent`, `CameraComponent`, `LightComponent`,
`RenderPropertiesComponent`, `RenderLayerComponent`,
`RendererOverrideComponent`. Volume/picking/clipping/bounding components arrive
with the modules that need them.

Applications add their own by simply using the template API:

```cpp
struct SurgicalInstrumentComponent { mvx::MeshHandle mesh; float shaftLength = 150.f; };
scene.addComponent<SurgicalInstrumentComponent>(e, data);
```

### How arbitrary component types are supported (design decision)

Options evaluated:

| Option | Verdict |
|---|---|
| Header-template API over EnTT | **Chosen.** Zero overhead, any copy/move-constructible `T`, typed multi-component iteration. Cost: EnTT headers are a *compile-time* dependency of `Scene.hpp` consumers. EnTT types never appear in a public signature. |
| Type-erased component storage behind a non-template ABI | Rejected for now: needs a runtime registration of construct/move/destroy thunks per type and loses typed iteration speed. It could be layered on later for plugin boundaries. |
| Explicit component registration | Not required: EnTT pools are created lazily. |
| Public EnTT adapter | Not offered. |

Limitations (documented, accepted):

* The consumer and MVX must be built against compatible EnTT versions (headers
  are inlined into the consumer). Pool identity uses `entt::type_hash`, which is
  stable across DLL boundaries (it is not RTTI based).
* Component types must be copyable or movable (EnTT requirement) and should be
  trivially cheap to move; heavy data belongs behind handles/`shared_ptr`.
* Reserved components cannot be added/removed by callers (static_assert).

## Change tracking

`getComponent` returns `const T&`. There is deliberately **no** mutable
accessor. Mutation is one of:

* `addComponent<T>(e, ...)` – marks the entity changed.
* `patchComponent<T>(e, fn)` – runs `fn(T&)` and then marks the entity changed
  (the callback form makes it impossible to forget).
* `replaceComponent<T>(e, value)`.
* `removeComponent<T>(e)`.
* dedicated methods (`setLocalTransform`, `setName`, `setParent`).

Each mutation bumps the scene version and records the entity in the pending
`SceneChangeSet` (created / changed / destroyed lists, deduplicated via a
per-entity stamp). `Scene::commit()` returns and clears it.

## Precedence of shared properties

Effective values at extraction:

* opacity = `Material.opacity × RenderProperties.opacity` (both default 1)
* wireframe = `RenderProperties.wireframe` (entity wins; materials have no
  wireframe override)
* render priority = `RenderProperties.renderPriority`
* visible = AND over ancestors of `Visibility.visible`
* render passes may *further restrict* (layers, queue category) but never
  broaden what the entity data says.
