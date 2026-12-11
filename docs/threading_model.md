# Threading model

| Subsystem | Owning thread | Thread-safe? |
|---|---|---|
| `Scene` (registry, hierarchy, components) | the application/GUI thread | **No.** Single-writer; no concurrent readers. |
| `SceneExtractor::extract(Scene&)` | same thread as `Scene` | – |
| `SceneRenderData` (`shared_ptr<const>`) | any thread after publication | Yes (immutable) |
| `MeshLibrary` / `IMeshProvider` | any | Yes (internal mutex; handed-out meshes are `shared_ptr<const>`) |
| `GraphicsContext`, `GpuMeshCache`, `Renderer*`, render graph execution, `Engine::render*` | the *render-owning* thread (the thread that created the context or the Qt Quick render thread) | **No** |
| `ILogger` | called from any MVX thread | implementations must be thread-safe |
| GPU readback callbacks | the render-owning thread, inside the frame that completes them (offscreen: inside `endOffscreenFrame`) | – |

```mermaid
sequenceDiagram
    participant GUI as GUI thread (Scene)
    participant X as SceneExtractor
    participant H as SnapshotMailbox
    participant R as Render thread
    GUI->>GUI: mutate Scene
    GUI->>X: extract(scene)
    X-->>GUI: shared_ptr<const SceneRenderData>
    GUI->>H: publish(snapshot)  (atomic store)
    R->>H: acquire()           (atomic load)
    R->>R: prepare, execute render graph with that snapshot
```

* **Single-threaded mode:** `Engine::render(scene, camera, target)` extracts
  and renders on the calling thread.
* **Qt Quick threaded rendering:** the GUI thread publishes snapshots during
  the synchronisation stage (when the GUI thread is blocked, so extraction can
  safely read the scene); the render thread only calls `Engine::renderView`.
* MVX never creates threads in this iteration. Optional MVX-managed render
  loops are deferred.
* **Shutdown:** the owner destroys the `Engine` on the render-owning thread
  (it calls `releaseResources`, then releases an *owned* context; a borrowed
  context is left untouched). Snapshots may outlive the engine; they hold no
  GPU resources.
* A `SnapshotMailbox` (a `std::atomic<std::shared_ptr<const SceneRenderData>>`
  wrapper) is the intended hand-off primitive; it is **not implemented yet**.
  Today the application passes `shared_ptr<const SceneRenderData>` to
  `Engine::renderSnapshot` itself.
