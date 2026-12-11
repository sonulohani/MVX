# Implementation roadmap

Every phase leaves the repository buildable and testable. Status is updated as
work lands.

| Phase | Scope | Status |
|---|---|---|
| 0 | Architecture, evaluation, ADRs, roadmap | done |
| 1 | CMake foundation, Core, graphics context (Vulkan QRhi), shaders, buffers/textures, offscreen target, frame, triangle, readback, tests | in this iteration |
| 2 | Scene: EnTT, entities, components, hierarchy, transforms, mesh/camera/visibility, snapshot/extraction, tests | in this iteration |
| 3 | Rendering foundation: render scene, renderer registry, queues, render graph, mesh renderer + material, custom component extraction, custom renderer/pass examples validated from a consumer | in this iteration |
| 4 | Qt Quick: `QQuickRhiItem` `SceneWindow`, cameras, `OrbitCameraController`, `MeshView`, borrowed context, host-managed frames | planned |
| 5 | Advanced mesh rendering: lighting variants, wireframe, MSAA resolve, layers, clipping, GPU picking, weighted-blended OIT | planned |
| 6 | Medical: `Imaging`, `Volume` (3D textures, ray marching, transfer functions, window/level), MPR, GPU slicing, landmarks, measurements, LPS/RAS utilities | planned |
| 7 | Depth peeling, A-buffer (capability gated), GPU CSG, large volumes, synchronized medical views, planning overlays | planned |
| 8 | Profiling hooks, budgets and eviction, pipeline cache, pooling, incremental sync, async uploads, benchmarks, packaging, API freeze | planned |

## Known simplifications in this iteration (honest list)

* `SceneExtractor` re-extracts the whole scene when the scene version changed
  (the change set exists and is exposed; consuming it for incremental extraction
  is Phase 8).
* `sampleCount` must be 1 (no MSAA resolve yet).
* Only the opaque queue, `OpaquePass` and `MeshRenderer` are built in; no
  transparency, picking, volume or compute pass is provided yet (the graph
  supports them).
* Native Vulkan interop, Qt Quick, `Imaging`, `Volume`, `Picking`, `Medical`
  modules are designed but not built.
* Resource budgets are tracked as estimates only.
* Static libraries: Qt resources (shaders) are embedded in `MVX::Rendering`;
  static builds require the consumer to link as documented by Qt for static
  resource libraries. Shared libraries are the tested configuration.
