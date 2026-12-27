# ADR-0016: Segmentation label maps as their own module, drawn and picked by one voxel traversal

Status: accepted (2026-12-27). Extends ADR-0006 and ADR-0015.

## Context
MVX had images but no label maps. Ids must stay exact, what is picked must be what is drawn, and `Volume` should not
have to know about labels.

## Decision
* A new module `MVX::Segmentation` over `Volume`, `Imaging` and `Rendering`, with its own library, component,
  renderer and picker. Picking goes through `IRenderer::pickHits`; `PickingSystem` is unchanged.
* The draw and pick shaders share one traversal (Amanatides and Woo, `texelFetch` only) with 8^3 occupancy blocks to
  skip empty space, instead of the fixed-step sampling of the image ray marcher. It visits every voxel, so ids at
  boundaries and thin structures are exact.
* A new hook, `IRenderer::pickPostProcessor`, lets one renderer add to another's hits. Volume hits get labels without
  `Volume` depending on `Segmentation`.
* Public API changes are additive: new enum values at the end, new members with defaults, new virtuals with defaults.
  `PickTargets::All` and `SceneWindow::PickEverything` now include segmentation; `Geometry`, the default of
  `Engine::pick*`, does not.

## Consequences
* 3D segmentation shows voxel faces and composites over the source image instead of interleaving with its DVR.
* GPU time grows with the voxels along the ray, not with the number of labels.
* Label maps are not streamed; a map that does not fit fails explicitly.

## Alternatives
* *Label support inside `VolumeRenderer`*: couples the image path to label semantics and its step-based sampling.
* *Surface extraction and mesh picking*: needs re-meshing on every edit and answers with a surface, not a voxel.
* *CPU ray casting of the label array*: a second implementation of visibility and clipping that can drift from the
  image, and blocks the calling thread on large maps.
