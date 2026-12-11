# Qt Quick integration (Phase 4, implemented)

`MVX::QtQuick` is optional and depends on `MVX::Engine`, never the other way
round.

```mermaid
sequenceDiagram
    participant QML as QML (GUI thread)
    participant Item as SceneWindow : QQuickRhiItem
    participant Sc as Session / mvx::Scene
    participant RT as QQuickRhiItemRenderer (render thread)
    participant Eng as mvx::Engine (borrowed QRhi)
    QML->>Item: property changes (MeshView, camera...)
    Item->>Sc: scene mutations (GUI thread)
    Note over Item,RT: synchronize() - GUI thread blocked
    Item->>RT: synchronize(): Engine::extract(Scene) -> SceneRenderData
    RT->>Eng: render(): renderHosted(data, camera, wrapped item texture, host cb)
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
* The item's QRhi is *borrowed* (`GraphicsContext::borrow`). MVX verifies the
  host's backend is Vulkan; otherwise `SceneWindow.error` explains why nothing
  is drawn (Qt Quick must be told to use Vulkan, see below).
* Frames are host-managed: `Engine::renderHosted` records into the command
  buffer Qt Quick hands to `render()` and never begins or ends a frame.
  Readback is not available in this mode.
* The item's own colour texture is rendered into directly
  (`OffscreenTarget::wrap`, which adds an MVX-owned depth texture and the
  clear/load render targets). `RenderConfig::sampleCount` > 1 renders into multisampled textures owned by the item and resolves into the item texture.
* Several `SceneWindow`s can show one `Session`. Each window builds its own
  `Engine` (they share the scene and `MeshLibrary`, not GPU caches).

## Building and using it

```
cmake -DMVX_BUILD_QTQUICK=ON ...        # needs Qt Quick; target MVX::QtQuick
```

```cpp
QGuiApplication app(argc, argv);
QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);   // before any window
mvx::qtquick::registerQmlTypes();                              // "MVX.QtQuick" 1.0
```

| Type | Role |
|---|---|
| `Session` | GUI-thread owner of the `Scene`, a shared `MeshLibrary`, the camera entity and its `OrbitCameraController`. `setEngineConfig` / `setEngineSetup` customise the engines views build (custom renderers, extractors, render graph). `MeshRenderer` is always registered. |
| `SceneWindow` | `QQuickRhiItem` that shows a session. Left drag orbits, right drag pans, wheel zooms (`interactive`). Exposes `error` and `framesRendered`. |
| `MeshView` | Declarative primitive (box, sphere, cylinder) that owns one entity; colour, opacity, wireframe, visibility, position. |
| `OrbitCameraController` | Z-up turntable camera in degrees/millimetres; `orbitBy`, `zoomBy`, `panBy`, `frame`. Writes the camera transform on every change. |

`examples/qtquick_viewer` shows the QML side.

## Threading

`Session` and its `Scene` belong to the GUI thread. `SceneWindow` extracts
`SceneRenderData` inside `synchronize()` (the GUI thread is blocked there, which
is what makes the read safe) and renders from it on the render thread. Each
change calls `Session::notifyChanged()`, which schedules a repaint of every
view. Do not mutate the scene from other threads.

## Known limitations

* GPU picking: `SceneWindow.pick(x, y)` returns a request id; the `picked(requestId, hit, point, entityId)`
  signal delivers the world-space surface point a frame or two later (`entityId` matches `MeshView.entityId`).
  It runs on the render thread via `Engine::pickHosted`; one pick is recorded per frame, extra requests queue.
  `SceneWindow.clicked` reports clicks to pick from.
* `MeshView` supports primitives only; load other meshes through
  `Session::meshLibrary()` and `Session::scene()` directly.
* `framesRendered` and `error` arrive via a queued call, so they trail the
  render thread slightly.
* Verified on Windows / Qt 6.12 / NVIDIA only.
