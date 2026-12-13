# ADR-0004: Application scene vs. render scene

Status: accepted (2026-12-11)

## Context
The GUI thread mutates the scene while a render thread (Qt Quick) renders.

## Requirements
No concurrent registry access; shared data not copied per frame; stable identity across both sides.

## Decision
The render side consumes an immutable SceneRenderData (shared_ptr<const>), built by SceneExtractor on the scene-owning thread. Snapshot items carry the MVX Entity for identity. Heavy data is referenced by handle. A SceneChangeSet records changes for incremental sync later.

## Alternatives
Locking the registry (contention); double-buffering the registry (memory, complexity); render-side proxies (more state).

## Tradeoffs
Full re-extract on change is simple and correct but O(scene); acceptable now.

## Consequences
Render thread needs no locks; snapshots are testable without a GPU.

## Known limitations
## Incremental extraction (implemented)
`Engine::extract` calls `Scene::commit()` and hands the `SceneChangeSet` to `SceneExtractor::extract(scene, ExtractionState&, changes)`. The dirty set is created + changed + destroyed entities plus the descendants of created/changed ones (world transform and effective visibility depend on ancestors). Clean entities reuse the item of the previous extraction (built-in meshes, lights, cameras and per-component custom extractors); the output order and content are identical to a full extraction (a randomized test checks this). The built-in items are cached before whole-scene extractors run, because those may edit the snapshot (CSG removes its operand meshes).
Contract for `addExtractor`: with the default `ExtractMode::Incremental` the item may depend only on the entity itself (its components, world transform, effective visibility); extractors that read other entities or external state must pass `ExtractMode::EveryExtraction`. If anyone else calls `Scene::commit()`, the change chain breaks and the engine falls back to one full extraction (detected through `fromVersion`). `Engine::lastExtractionStats()` reports reused vs redone items.
