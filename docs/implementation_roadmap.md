# Implementation roadmap

Every phase leaves the repository buildable and testable. Status is updated as
work lands.

| Phase | Scope | Status |
|---|---|---|
| 0 | Architecture, evaluation, ADRs, roadmap | done |
| 1 | CMake foundation, Core, graphics context (Vulkan QRhi), shaders, buffers/textures, offscreen target, frame, triangle, readback, tests | done |
| 2 | Scene: EnTT, entities, components, hierarchy, transforms, mesh/camera/visibility, snapshot/extraction, tests | done |
| 3 | Rendering foundation: render scene, renderer registry, queues, render graph, mesh renderer + material, custom component extraction, custom renderer/pass examples validated from a consumer | done |
| 4 | Qt Quick: `QQuickRhiItem` `SceneWindow`, cameras, `OrbitCameraController`, `MeshView`, borrowed context, host-managed frames | done (optional `MVX_BUILD_QTQUICK`) |
| 5 | Advanced mesh rendering: lighting variants, wireframe, MSAA resolve, layers, clipping, GPU picking, weighted-blended OIT | done (see [mesh_rendering.md](mesh_rendering.md)) |
| 6 | Medical: `Imaging`, `Volume` (3D textures, ray marching, transfer functions, window/level), MPR, GPU slicing, landmarks, measurements, LPS/RAS utilities | done (see [medical_imaging_and_volume.md](medical_imaging_and_volume.md)); NRRD, NIfTI and (uncompressed) DICOM loaders were added later, a Qt Quick wrapper is not included; bricked volume streaming is in [volume_streaming.md](volume_streaming.md) |
| 7 | Depth peeling, synchronized MPR views, line overlays, large-volume downsampling | done (see [depth_peeling_and_mpr_views.md](depth_peeling_and_mpr_views.md)); A-buffer OIT done (see [abuffer_oit.md](abuffer_oit.md)); a Qt Quick volume wrapper is not included |
| 7b | GPU CSG preview (`MVX::Csg`): cut/paint of a base by up to 15 tools per base, per-pixel fragment storage, Qt Quick `CSGVisualizer` | done (see [gpu_csg.md](gpu_csg.md)); CSG picking and surface coordinates done; no scene-wide OIT |
| 7c | Visualization primitives (`MVX::Annotation`): point, line, polyline, plane, arrow, text, point cloud, scalar-field heat map, transform gizmo, orientation marker, measurement, crosshair; Qt Quick wrappers; native and Qt examples | done (see [annotations.md](annotations.md)) |
| 8 | Profiling hooks, budgets and eviction, pipeline cache, pooling, async uploads, benchmarks, packaging, API freeze | done (see [resource_management.md](resource_management.md) and [api_stability.md](api_stability.md)); see the list below for what remains |
| 9 | Segmentation (`MVX::Segmentation`): 8/16/32-bit label maps, slice and 3D rendering, GPU label picking, Qt Quick `LabelVolume` / `SegmentationView` | done (see [segmentation.md](segmentation.md) and [segmentation_picking.md](segmentation_picking.md)); not streamed |

## Hardening tracks

| Track | Priority | Status |
|---|---|---|
| GPU resource lifetime management | P0 | done (see [resource_management.md](resource_management.md)): thread-safe deferred destruction, retire before the first frame / after teardown, live/retired resource stats and a leak report when a device dies with live resources, and tracking of every raw pointer between RHI objects (SRB to buffers/textures/samplers, pipelines to SRB and render pass, render targets to attachments and render pass, the command being recorded) so deleting or recreating a resource invalidates its dependents instead of dangling. Remaining: deleting a referenced resource must be serialised with recording on the same device; device loss only reports the failed fence wait and does not change how retired objects are freed; budget eviction covers unused meshes only (volumes and render targets are never evicted). |

## Known simplifications done (honest list)

* `SceneExtractor` extracts incrementally (see ADR-0004): the engine feeds it the scene's change
  set and only changed entities and their subtrees are redone. Whole-scene extractors (CSG) still run
  on every extraction.
* MSAA and weighted blended OIT (and depth peeling) are mutually exclusive (they fall back to sorted blending on a multisampled target); the A-buffer works with MSAA. Picking covers meshes, CSG, volumes, label maps, annotations and custom renderers, also inside host frames; see the limitations in [picking_system.md](picking_system.md).
* Built in: `OpaquePass`, `TransparentPass` (alpha-blended meshes, back to front)
  and `MeshRenderer`. No volume or compute pass is provided yet (the
  graph supports them). Only the view colour/depth attachments can be bound by
  `beginRenderPass`; transient graph attachments are validated but not allocated.
* The offscreen target uses a depth *texture* because QRhi never stores depth
  renderbuffer contents between passes.
* Install/export is supported (`MVX_INSTALL=ON`) but requires an installed EnTT;
  a FetchContent copy cannot be exported.
* Native Vulkan interop is designed but not built.
* Phase 8 leftovers: GPU uploads still happen on the render thread inside the frame (no transfer queue); only mesh
  vertex preparation can run on a worker, and volume uploads are not asynchronous. Pipelines are cached per device
  (and persisted) but not pooled by description beyond that; the render graph still allocates each transient
  separately. There is no GPU timestamp profiling yet, only CPU zones. The package test needs an installed EnTT.
* The GPU memory budget evicts unused meshes only; volumes and render targets are never evicted, so they can exceed it (reported).
* Static libraries: Qt resources (shaders) are embedded in `MVX::Rendering`;
  static builds require the consumer to link as documented by Qt for static
  resource libraries. Shared libraries are the tested configuration.
