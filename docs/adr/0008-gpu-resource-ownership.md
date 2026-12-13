# ADR-0008: GPU resource ownership and handles

Status: accepted (2026-12-11)

## Context
Large meshes and volumes must not be re-uploaded; resources must outlive in-flight work.

## Requirements
Typed handles; revisioned assets; deferred destruction; resource sharing across views.

## Decision
CPU assets are shared_ptr<const> behind generation handles (MeshHandle). GPU copies live in GpuMeshCache keyed by handle and revision. GPU objects are RAII wrappers that call QRhiResource::deleteLater().

## Alternatives
One handle type for CPU+GPU (conflates lifetimes); own fence-based deferred queue (QRhi already does it).

## Tradeoffs
GPU state per engine, rebuilt on device loss.

## Consequences
Views share GPU meshes; unchanged data is never re-uploaded.

## Known limitations
Budgets are estimates only for now.

Update (2026-12-13): GPU state is no longer per engine. Meshes and volume textures live in device-wide, reference-counted caches shared by every view of a device; see ADR-0014.
