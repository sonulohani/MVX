# Picking

GPU picking of everything MVX draws: meshes, CSG results, ray marched and sliced volumes, segmentation label maps
([segmentation_picking.md](segmentation_picking.md)), annotations and gizmos, and an application's own renderers. No path searches triangles on the CPU. Decision record:
[ADR-0015](adr/0015-unified-picking.md).

## Architecture and module dependencies

| Part | Module | Role |
|---|---|---|
| `PickQuery`, `PickHit`, `pickHitBefore` (`PickTypes.hpp`) | Rendering | the contract |
| `PickTarget`, `PickBufferPool`, `pickViewProjection` (`PickSupport.hpp`) | Rendering | GPU helpers for pickers |
| `IRenderer::pickHits`, `pickTargets`, `pickMemoryBytes` | Rendering | renderer extension points |
| `MeshPicker` | Rendering | ordinary meshes |
| `VolumeRenderer`, `StreamingVolumeRenderer`, `CsgRenderer`, `AnnotationRenderer` | Volume, Csg, Annotation | their own picking |
| `SegmentationRenderer` | Segmentation | label maps, in 3D and on slices |
| `Engine::pick*` | Engine | asks every source, orders the hits |
| `PickingSystem` | **Picking** (optional, `MVX_BUILD_PICKING`, on by default) | asynchronous requests |

`MVX::Picking` depends on `MVX::Engine` only; nothing below depends on it, and none of it uses Qt.
`MVX::QtQuick` links it.

## Public API

Synchronous (submits a frame of its own and waits; unavailable while a host frame is being recorded):

```cpp
mvx::PickOptions o;
o.viewport = size;                      // device pixels
o.pixel = cursor;                       // top-left origin
o.query.targets = mvx::PickTargets::All;
o.query.maxHits = 4;
auto hits = engine.pickHits(engine.extract(scene), camera, o);
```

`pick()` and `pickPoint()` are unchanged in signature. Their default targets are `PickTargets::Geometry`
(meshes, CSG, custom renderers), so volumes and annotations do not start appearing in existing applications.

Recording into a frame you have open (host or swap chain frame), any number per frame:

```cpp
engine.pickHitsHosted(snapshot, camera, o, commandBuffer, [](mvx::PickAnswer a) { ... });
```

Asynchronous requests:

```cpp
mvx::PickingSystem picking(*engine);
mvx::PickRequest r;                     // targets everything by default
r.snapshot = engine->extract(scene);
r.camera = camera;
r.options.viewport = size;
r.options.pixel = cursor;
r.coalesceKey = 1;                      // hovering: only the newest waits
picking.request(r, [](const mvx::PickResult& result) { ... });
// standalone, once per loop iteration:      picking.update();
// or inside a host frame you are recording: picking.record(commandBuffer);
```

### Results

`PickHit`: `entity`, `surface`, `position` (world), `normal` / `hasNormal`, `distance`, `tool`, `layer`,
`priority`, `screenDistance` and a typed `detail`, read with `hit.as<D>()`:

| Detail | Contents |
|---|---|
| `MeshPickDetail` | mesh handle, triangle index, nearest vertex, barycentrics, local position and normal, face normal |
| `VolumePickDetail` | volume handle (or bricked handle), patient position (mm), continuous voxel coordinates, nearest index, stored and rescaled value (HU), pyramid level, the policy used; with `segmentation.annotateVolumeHits`, the `label` there |
| `SegmentationPickDetail` | label map, label id and table entry, patient position, label and source voxels, image value, revisions, policy |
| `CsgPickDetail` | base, tool, the entity whose mesh the surface is, class (original, cut, painted, paint interior) |
| `AnnotationPickDetail` | part (stroke, surface, point, segment, gizmo handle), element index, screen distance |
| `CustomPickDetail` | renderer id, element, `std::any` |

`PickResult` adds the request id, status (`Completed`, `Cancelled`, `Superseded`, `Failed`), view id, scene id
and version, latency, and GPU time where the device has timestamps.

**Order** (`pickHitBefore`): gizmos, then overlays (on-top annotations, meshes without depth test), then the
scene by distance. Among gizmos and overlays the higher `priority` (annotation draw order) wins, then the
smaller screen distance. A mesh wins over another source at the same depth, and a segmentation over the volume it
overlays.

**Multi-hit limits**: at most `kMaxPickHits` (64). Meshes give one hit per entity (not every surface layer of
one mesh), volumes and annotation items one each, CSG one per base, segmentations one each (one per region with
`SegmentationPickPolicy::AllRegions`), a custom renderer whatever it returns.

## Request lifecycle

`request()` queues (any thread) → `update()` or `record()` records at most `maxRequestsPerFrame` (16) into one
frame, with at most `maxInFlight` (64) unanswered → the readback of that frame completes → the callback runs,
exactly once per accepted request. `request()` fails beyond `maxPending` (1024). `cancel`, `cancelView` and
`cancelAll` answer with `Cancelled`; a newer request with the same non-zero `coalesceKey` answers the queued
older one with `Superseded` and takes its place in the queue.

The answer describes the *snapshot* that was picked. If the scene may have changed since, use
`result.isStale(scene)` and `result.removeDestroyed(scene)` before acting on entities.

## Threading and lifetime

* `request`, `cancel*` and `stats` are thread-safe. `record`, `update`, `flush` and destruction belong to the
  engine's render thread, and callbacks run there (the destructor's `Cancelled` callbacks run on the destroying
  thread).
* Destroy the `PickingSystem` before the `Engine`. If the engine goes first, outstanding requests answer `Failed`.
* Callbacks own what they need: snapshots, renderers and cameras may be gone when a pick is answered. A callback
  may make new requests. Your captures must outlive the request (cancel, or capture weak references).
* Device loss: offscreen and polled readbacks complete with no data and the request answers `Failed`. In a host's
  frames MVX only learns of a lost device from its own Vulkan calls; a host that stops beginning frames gets no
  further callbacks until the `PickingSystem` is destroyed.

## Qt Quick

`SceneWindow` converts item coordinates to device pixels (high-DPI), records any number of picks per frame and
delivers answers on the GUI thread. Delivery goes through a relay that the item clears in its destructor, so a
closed window receives nothing.

* `pick(x, y)` → `picked` / `pickedSurface` (surfaces only, as before).
* `pickDetailed(x, y, maxHits, targets)` → `pickFinished` (QML maps) and `pickCompleted` (C++ `PickResult`).
* `hoverPicking: true` → `hovered`, coalesced; also while dragging.
* `pickTargets`, `cancelPick(id)`, `pickingStatistics()`.

Label maps have `LabelVolume` and `SegmentationView` ([segmentation.md](segmentation.md#qt-quick)); their hits add
`labelId`, `labelName`, `value` and the voxel fields to the QML maps. Image volumes have no QML components of their
own; add them with `Session::setEngineSetup` and they are picked like any other.

## Custom renderers

Override on your `IRenderer`; nothing in MVX changes (worked example: `examples/custom_extension`):

* `pickHits(request, done)`: record into `request.commandBuffer` (open, outside any pass) and call `done` once
  from the readback callback. Return false, without ever calling `done`, when there is nothing to pick or a
  resource is missing. Do not wait for the GPU. Capture by value.
* `pickTargets()`: which `PickTargets` bit asks you (default `Custom`).
* `pickMemoryBytes()`: for statistics.
* `pickPostProcessor(request)`: returns a function that adds to the hits of other renderers after they are ordered.
* Set `*request.unsupported` when something that was asked for cannot be picked at all: the request then fails with
  that message instead of answering as if nothing were there.

`PickTarget` gives an N x 1 target (one column per object, so one pass answers for all), `pickViewProjection`
the matrix that makes the picked pixel fill a column, and `PickBufferPool` per-frame uniform buffers. Set the
position, entity, surface and detail; MVX sets `distance`, orders and truncates. The older single-hit
`IRenderer::pick()` still works.

## GPU implementation

Every picker draws into its own N x 1 offscreen target and reads it back; the view's images are not touched,
pick passes run after the render graph, and only core Vulkan features are required.

* **Meshes**: vertices and indices are pulled from storage buffers, so the triangle index is known without
  `gl_PrimitiveID` (which needs `geometryShader`). Four targets (the guaranteed minimum): integer ids
  (object, triangle, nearest vertex, face normal) and world position, normal and local position with the
  barycentrics. Normals use the inverse transpose of the model matrix.
* **Volumes**: one fragment marches the pixel's ray with the render shader's ray setup and sample positions and
  writes the chosen sample; the CPU derives voxel coordinates and reads the value from the source volume. Streamed
  volumes use the resident bricks and report their pyramid level; a pick never triggers loading.
* **CSG**: the fragment list of one pixel, resolved like the image.
* **Annotations**: strokes test their screen distance to the pixel, triangles are rasterized; the depth buffer
  keeps the nearest primitive of each item.

## Policies

* **What is pickable** is what is drawn: hidden entities, other layers (`PickOptions::layerMask`) and meshes with
  zero opacity are not. Clip planes apply to meshes and segmentations, which are clipped when drawn, not to image
  volumes.
* **Transparency**: picking is geometric and therefore the same with sorted, weighted blended, depth peeled and
  A-buffer rendering. Blending has no single visible surface, so choose: `Any` (nearest surface, default),
  `SkipTranslucent` (meshes and CSG bases below `opaqueThreshold` are ignored), `PreferOpaque` (meshes: an opaque
  mesh behind wins over a translucent one in front; single-hit queries). `maxHits > 1` returns the stack.
  Volumes are governed by their own policy.
* **Volume samples** (`PickQuery::volume.policy`): `Auto` (DVR: accumulated opacity reaching
  `opacityThreshold`, 0.1; MIP: the maximum), `FirstVisible`, `OpacityThreshold`, `IntensityThreshold`,
  `MaxIntensity`. MPR and oblique slices always report the ray's intersection with the plane.
* **Annotations**: `annotationTolerancePixels` (4) around strokes and markers; dashes and ring interiors count as
  solid.

## Coordinate systems

| Space | Meaning |
|---|---|
| Pixel | top-left origin, device pixels of `viewport` |
| World | `PickHit::position`, `normal` |
| Mesh local | `MeshPickDetail::localPosition`, `localNormal` |
| Patient (mm) | `VolumePickDetail::patientPosition`; world = entity transform x patient |
| Voxel | continuous, centres at integers; `index` is the nearest voxel of the *source* volume |

Volume normals are the data gradient (DVR, facing lower values) or the slice plane normal; MIP has none.
Screen- and corner-space annotations have no world position: theirs is on the near plane under the pixel.

## Resources

Targets, uniform buffers and readback buffers are pooled and reused; readbacks are retired with their frame.
`PickingStats` counts submitted, completed, cancelled, superseded, failed, pending, in flight, GPU time, latency
and memory. `Engine::pickMemoryBytes()` covers the synchronous paths.

## Performance

`mvx_bench pick` (Release, RTX 3050 Ti laptop, Ryzen 7 6800H, 1024 x 1024 view, 200 picks each). "CPU" is
`PickingSystem::update()` including recording; latency includes the benchmark's 0.5 ms loop sleep.

| Scene | Sync round trip | CPU | GPU | Latency |
|---|---|---|---|---|
| 1 mesh, 20k triangles | 0.06 ms | 0.034 ms | 0.023 ms | 0.59 ms |
| 1 mesh, 200k triangles | 0.15 ms | 0.034 ms | 0.11 ms | 0.59 ms |
| 1 mesh, 2M triangles | 0.99 ms | 0.032 ms | 0.86 ms | 2.6 ms |
| 500 meshes | 0.72 ms | 0.19 ms | 0.52 ms | 0.79 ms |
| CT 384^3 DVR | 0.14 ms | 0.036 ms | 0.040 ms | 0.59 ms |
| CT 384^3 MIP | 0.33 ms | 0.046 ms | 0.23 ms | 0.61 ms |
| CT 384^3, three MPR views | 0.10 ms | 0.092 ms | 0.014 ms | 0.65 ms |
| CSG, 4 bases, 16 tools | 0.08 ms | 0.047 ms | 0.039 ms | 0.61 ms |

CPU cost does not depend on the triangle count; it grows with the number of objects. GPU time of a mesh pick
is linear in the triangles rasterized (there is no GPU acceleration structure). When the GPU is behind,
`update()` leaves requests queued and hovering coalesces.

## Limitations

* Readback latency is that of the frame ring (`hostFramesInFlight`, or the offscreen frame); it is not a separate
  setting.
* Mesh multi-hit gives one hit per entity.
* A pick uses one sample at the pixel centre: on silhouettes it can differ from a multisampled image by a pixel.
* Segmentation maps are not streamed ([segmentation.md](segmentation.md#limitations)).
* Streamed volumes can only be picked where bricks are resident.
* One pick tests at most 4096 annotation items; in a multi-hit query, meshes beyond the first 4096 share columns
  and can hide each other in the result list.

## Examples

`examples/native/picking_viewer` (meshes with triangle, barycentric and normal display, CT volume and MPR, CSG,
annotations and gizmo, asynchronous hovering; `report` prints fixed picks), `examples/qtquick/picking_viewer`,
`examples/custom_extension` (a custom renderer), and the `segmentation_viewer` examples.
