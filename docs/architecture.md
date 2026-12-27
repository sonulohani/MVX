# MVX architecture

MVX is a GPU-first medical visualization library. Its guiding sentence:

> ECS for data, scene graph for spatial relationships, render graph for GPU
> execution, QRhi for graphics abstraction, Vulkan for GPU acceleration.

This document is the entry point. Details live in the linked documents.

## 1. High-level system

```mermaid
flowchart TD
    App["Consuming application<br/>C++ / Qt / QML / extensions"]
    Cfg["Engine configuration and orchestration<br/>EngineBuilder, EngineConfig, registries"]
    Scene["Application scene (mvx::Scene)<br/>EnTT storage, hierarchy, transforms,<br/>built-in + custom components"]
    Sync["Synchronization boundary<br/>SceneChangeSet, immutable SceneRenderData"]
    RS["Render scene<br/>extracted render data, render queues"]
    Rend["Rendering infrastructure<br/>renderers, render graph, passes"]
    Gfx["Graphics infrastructure<br/>GraphicsContext, GPU resources, QRhi"]
    Vk[["Vulkan"]]

    App --> Cfg --> Scene --> Sync --> RS --> Rend --> Gfx --> Vk
```

## 2. Layers and dependency direction

Dependencies flow downwards only. A lower layer never names a higher one.

| Layer | Modules (built now) | Planned |
|---|---|---|
| Medical visualization | – | `Medical`, `Volume`, `Imaging`, `Picking` ([picking](picking_system.md)) |
| Scene and data | `Scene`, `Geometry` | – |
| Rendering | `Rendering` | – |
| Graphics | `Graphics` | native Vulkan interop (opt-in) |
| Foundation | `Core` | – |
| Orchestration | `Engine` (depends on all of the above) | `QtQuick` |

Hard rules, enforced by CMake target links and tests:

* `Graphics` knows nothing about scenes, geometry or medicine.
* `Scene` knows nothing about QRhi, Vulkan or GPU command buffers.
* `Geometry` holds CPU data only; it never owns GPU resources.
* Medical concepts exist only in `Medical`/`Volume`/`Imaging`.
* Qt Quick is an optional integration layer, never a dependency of the core.

See [module_dependencies.md](module_dependencies.md).

## 3. The three structures

```mermaid
flowchart LR
    subgraph Data["ECS: data"]
      E[Entity] --- C1[Name]
      E --- C2[Transform]
      E --- C3[Mesh / Camera / Light / ...]
      E --- C4[Application components]
    end
    subgraph Space["Scene graph: spatial relations"]
      H["Hierarchy component<br/>parent / first child / siblings"]
    end
    subgraph Exec["Render graph: GPU execution"]
      P1[Pass A] --> P2[Pass B] --> P3[Pass C]
    end
    Data --- Space
    Data -- "extraction" --> Exec
```

An entity is the *only* identity. It becomes a scene node by carrying
`HierarchyComponent` and `TransformComponent`; there is no second node object.
See [scene_graph.md](scene_graph.md) and
[entity_component_model.md](entity_component_model.md).

## 4. Application scene vs. render scene

The mutable `Scene` belongs to the application/GUI thread. Rendering consumes
only an immutable `SceneRenderData` produced by `SceneExtractor`. The render side
never touches the EnTT registry. See [threading_model.md](threading_model.md).

```mermaid
flowchart LR
    subgraph GUI["Application / GUI thread"]
      S[Scene] -->|commit| CS[SceneChangeSet]
      S -->|extract| SN["SceneRenderData (immutable, shared_ptr)"]
    end
    subgraph RT["Render thread / render-owning thread"]
      RSC["RenderScene = current snapshot + GPU caches"] --> Q[RenderQueues]
      Q --> G[Render graph execution]
    end
    SN -- "hand-off (one atomic pointer swap)" --> RSC
```

## 5. Extensibility levels

1. **Custom renderers** – implement `IRenderer`, register with the builder.
2. **Custom passes** – implement `IRenderPass`, add to a `RenderGraph`; the
   graph orders passes by declared resource reads/writes.
3. **Native Vulkan** – optional, capability gated, via
   `QRhiNativeHandles`; see [vulkan_interoperability.md](vulkan_interoperability.md).

Built-in renderers and passes (`MeshRenderer`, `OpaquePass`) use exactly the
same public interfaces. See [extension_api.md](extension_api.md).

## 6. Document map

| Topic | Document |
|---|---|
| Module graph | [module_dependencies.md](module_dependencies.md) |
| Dependencies | [dependencies.md](dependencies.md) |
| QRhi/Vulkan capability evaluation, risks | [qrhi_capabilities.md](qrhi_capabilities.md) |
| Scene graph and transforms | [scene_graph.md](scene_graph.md) |
| Components | [entity_component_model.md](entity_component_model.md) |
| Render graph | [render_graph.md](render_graph.md) |
| Renderers and queues | [renderer_architecture.md](renderer_architecture.md) |
| Configuration | [engine_configuration.md](engine_configuration.md) |
| Extension API | [extension_api.md](extension_api.md) |
| Threads | [threading_model.md](threading_model.md) |
| Frames | [frame_lifecycle.md](frame_lifecycle.md) |
| GPU resources, context ownership | [resource_management.md](resource_management.md) |
| Vulkan interop | [vulkan_interoperability.md](vulkan_interoperability.md) |
| API stability, versioning, packaging | [api_stability.md](api_stability.md) |
| Qt Quick | [qtquick_integration.md](qtquick_integration.md) |
| Medical coordinates | [medical_coordinates.md](medical_coordinates.md) |
| Tests | [testing_strategy.md](testing_strategy.md) |
| Roadmap and status | [implementation_roadmap.md](implementation_roadmap.md) |
| Decisions | [adr/](adr/) |
