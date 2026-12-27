# ADR-0015: One picking contract, per-renderer GPU pickers, asynchronous requests on top

Status: accepted (2026-12-27). Extends ADR-0006.

## Context
Picking covered meshes and CSG, one surface per query, one pick per frame inside a host frame, and blocked
otherwise. Volumes, slices and annotations could not be picked on the GPU.

## Decision
* The contract (`PickQuery`, `PickHit` with a typed detail variant, ordering) and the mesh picker stay in
  `MVX::Rendering`; each renderer picks what it draws through `IRenderer::pickHits`. There is no central picker
  that knows other modules.
* `MVX::Picking` holds only request management and depends on `Engine`'s public API. The earlier plan
  (`Picking → Rendering`) would have had to duplicate the engine's view setup and renderer dispatch.
* Pick passes are recorded after the render graph, into private targets. The graph only binds the view's colour
  and depth, and picking must not disturb them.
* Ids come from vertex pulling, not `gl_PrimitiveID`, so adopted devices without `geometryShader` work.
* Existing `Engine::pick*` defaults stay restricted to surfaces. New behaviour is opt-in.
* The provisional RHI gained `RGBA32UI` targets, a non-blocking offscreen submit with readback polling, pooled
  readback buffers and timers.

## Consequences
* Mesh hits now carry a normal (`hasNormal` used to be false for them).
* A renderer that draws something and does not implement `pickHits` is not pickable.
* Picking follows geometry, not the blended image; transparency choices are explicit options.

## Alternatives
* *CPU ray casting with acceleration structures*: duplicates visibility, clipping, CSG and transfer functions,
  and drifts from what is on screen.
* *A full-screen id buffer written with every frame*: costs every frame whether or not anything is picked, and
  cannot express volume or multi-hit queries.
