# Frame lifecycle

```mermaid
sequenceDiagram
    participant App
    participant Eng as Engine
    participant Ex as SceneExtractor
    participant Cache as GpuMeshCache
    participant R as Renderers
    participant G as Render graph
    participant RHI as QRhi
    App->>Eng: render(scene, camera, target)
    Eng->>Ex: commit + extract (skipped when scene version unchanged)
    Eng->>RHI: beginOffscreenFrame  (engine-managed frame)
    Eng->>Cache: sync meshes (upload only when revision changed)
    Eng->>R: prepare(RenderScene, FramePrepareContext)
    Eng->>Eng: sort render queues
    Eng->>G: execute (compile cached)
    G->>RHI: begin/end passes, draw
    Eng->>RHI: readback update (if requested)
    Eng->>RHI: endOffscreenFrame (waits, readbacks complete)
    Eng->>Cache: retire deferred resources
    Eng-->>App: Result<FrameStats>
```

The twelve conceptual steps of the specification map as: 1–2 application +
`Scene::commit`; 3 extract / snapshot; 4–5 resource sync and uploads (batched
into one `QRhiResourceUpdateBatch`); 6 renderer `prepare`; 7 compile (cached);
8–9 pass execution; 10 readback; 11–12 frame end and `deleteLater`-based
retirement.

## Frame modes

| `FrameMode` | Who begins/ends the QRhi frame | Status |
|---|---|---|
| `EngineOffscreen` | MVX (`beginOffscreenFrame`) on an owned or borrowed context with no frame active | implemented |
| `HostManaged` | The host; MVX records into the host's `QRhiCommandBuffer` and never begins/ends a frame | designed (Phase 4, Qt Quick) |
| `EngineSwapChain` | MVX with a `QRhiSwapChain` | not planned (Qt Quick and offscreen cover the use cases) |

`Engine::render` never assumes "one call = one frame": the render graph
executor works against a `FrameSession` which is either engine-owned or
host-provided.

Context recreation/resizing: a render target description change recreates
only the affected `QRhiTexture`/`QRhiRenderTarget` objects; device loss
triggers `releaseResources` on every renderer and cache, then `initialize`.
