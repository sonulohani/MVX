# Qt Quick integration (design, Phase 4)

`MVX::QtQuick` is optional and depends on `MVX::Engine`, never the other way
round.

```mermaid
sequenceDiagram
    participant QML as QML (GUI thread)
    participant Item as SceneWindow : QQuickRhiItem
    participant Sc as mvx::Scene
    participant RT as QQuickRhiItemRenderer (render thread)
    participant Eng as mvx::Engine (borrowed QRhi)
    QML->>Item: property changes (MeshView, camera...)
    Item->>Sc: scene mutations (GUI thread)
    Note over Item,RT: synchronize() - GUI thread blocked
    Item->>RT: extract(Scene) -> snapshot
    RT->>Eng: renderView(snapshot, view, host cb/target)
    Eng-->>RT: draws into the item's texture
```

## QQuickRhiItem vs QSGRenderNode

| | `QQuickRhiItem` | `QSGRenderNode` |
|---|---|---|
| Rendering | offscreen texture composited by the scene graph | inline in the scene graph's pass |
| Fit with render graph | excellent (own render targets, multiple passes, MSAA resolve) | poor (must live inside Qt's render pass, no custom targets) |
| QRhi access | `rhi()`, `colorTexture()`, `renderTarget()` | `commandBuffer()`, `renderTarget()` |
| Cost | one extra composition | none |

**Decision:** start with `QQuickRhiItem`; revisit `QSGRenderNode` only if
composition cost shows up in profiles.

## Rules

* QML types are thin front ends: they own `Entity` handles and write
  components through `Scene`; they never own GPU objects.
* The item's QRhi is *borrowed* (`GraphicsContext::borrow`); on
  `releaseResources()`/`initialize()` the engine releases and rebuilds GPU
  state. MVX verifies the host's backend is Vulkan before initializing.
* Frames are host-managed (`FrameMode::HostManaged`).
* Several `SceneWindow`s = several `RenderView`s, optionally sharing one
  `Engine`/`Scene`.

Nothing in this document is built yet; see the [roadmap](implementation_roadmap.md).
