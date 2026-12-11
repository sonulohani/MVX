# Resource management and graphics-context ownership

## Context ownership

```mermaid
flowchart TD
    subgraph A["Model A: MVX-owned"]
      A1[QVulkanInstance] --> A2[QRhi] --> A3[MVX frames, targets, resources]
    end
    subgraph B["Model B: borrowed"]
      B1["Host QRhi (Qt Quick, other app)"] -. not owned .-> B2[GraphicsContext view]
      B2 --> B3["MVX resources (owned by MVX)"]
    end
```

| Term | Meaning | Examples |
|---|---|---|
| Owned | created and destroyed by MVX | `GpuMeshCache` buffers, transient textures, an owned `QRhi` |
| Borrowed | exists in the host; MVX uses it and must not destroy it | host `QRhi`, host command buffer |
| Imported | host-created resource used as a render-graph input | the view colour texture handed to `render()` |
| Shared | one resource used by several views/engines | meshes shared across `RenderView`s via the cache |

`GraphicsContext::createOwned(config, logger)` builds Model A.
`GraphicsContext::borrow(QRhi*)` builds Model B: the destructor never deletes the
`QRhi`/instance, `ownsDevice()` is false, and MVX never calls
`beginFrame`/`endFrame` unless the caller selects `EngineOffscreen` while the
host has no frame in flight. An owned context destroys its resources *before*
the `QRhi`; destruction order is enforced in the destructor.

## Handles

`Handle<Tag>` = `{uint32 index, uint32 generation}` (+ store id for ownership
validation in `MeshLibrary`). Typed aliases: `MeshHandle`, `VolumeHandle`,
`MaterialHandle`, `TextureHandle`, ... A *CPU asset handle* (`MeshHandle`) is
distinct from GPU state: the GPU copy lives in `GpuMeshCache`, keyed by
handle, and is rebuilt when the provider's revision changes. One asset may be
resident on several devices/engines, or not at all.

## Lifecycle of a GPU mesh

```mermaid
stateDiagram-v2
    [*] --> Absent
    Absent --> Resident: prepare() sees handle, uploads (batched)
    Resident --> Resident: revision unchanged, no work
    Resident --> Stale: provider revision changed
    Stale --> Resident: re-upload (old buffers deleteLater)
    Resident --> Retired: handle destroyed / engine shutdown
    Retired --> [*]: buffers deleteLater (after in-flight frames)
```

## Rules

* No per-frame uploads of unchanged data (revision compare).
* Destruction goes through `QRhiResource::deleteLater()`, which QRhi defers
  until in-flight frames have completed.
* Device loss / context invalidation: the engine calls `releaseResources()` on
  caches and renderers, discards graph-owned transients, and re-initializes on
  the new device. CPU assets are untouched.
* Budget: `ResourceConfig::gpuMemoryBudget` is tracked as a *soft estimate*
  (sum of buffer/texture byte sizes created by MVX) and reported through
  diagnostics; hard eviction is Phase 8.
