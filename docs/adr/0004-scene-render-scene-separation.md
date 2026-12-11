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
Incremental extraction is not implemented yet.
