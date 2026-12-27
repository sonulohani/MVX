# Advanced mesh rendering (Phase 5)

Everything here is built on `MeshRenderer` and the default passes. Nothing needs
an optional device feature except wireframe (`nonFillPolygonMode`) and OIT
(two colour attachments, RGBA16F and R16F render targets).

## Shading models

`MaterialComponent::shading` selects the fragment path:

| Model | Result |
|---|---|
| `Lit` (default) | Blinn-Phong with the view's directional light |
| `Flat` | lit, one normal per triangle (screen-space derivatives, oriented to the viewer) |
| `Unlit` | base colour only: segmentation masks, labels, overlays |
| `Normals` | world-space normal as colour, for debugging |

## Layers, wireframe, clipping

* Layers: `RenderLayerComponent::mask` against `RenderOptions::layerMask`
  (unchanged since Phase 3; also honoured by picking).
* Wireframe: `RenderPropertiesComponent::wireframe`.
* Clipping: `RenderOptions::clipPlanes` (up to `RenderView::kMaxClipPlanes` = 6)
  are world-space half-spaces; geometry with `dot(n, p) + d < 0` is discarded in
  the fragment shader, so no device feature is needed. Planes are applied to
  rendering and to picking.

## MSAA

`OffscreenTarget::create(ctx, size, format, sampleCount)` (and `wrap(...)`)
allocate multisampled colour and depth *textures*. The graph's passes draw into
them (the first clears, later ones preserve), and the engine ends the frame with
an empty pass whose colour attachment resolves into the single-sampled texture,
which is what `colorTexture()`, readback and Qt Quick see. Renderers must create
pipelines with `FramePrepareContext::sampleCount()`.
`RenderConfig::sampleCount` is the count hosts (the Qt Quick item) use; support
is checked against `QRhi::supportedSampleCounts()` when the target is created.

## GPU picking

`Engine::pick(snapshot, camera, PickOptions{viewport, pixel, layerMask, clipPlanes})` returns the entity at a
pixel; `pickPoint` the whole `PickHit`: position, normal and a `MeshPickDetail` (triangle, barycentrics, nearest
vertex, local position and normal). The mesh picker renders through a projection cropped to the pixel, so
nothing is searched on the CPU. `pickSurfaceCoordinates` (`<mvx/rendering/PickCoordinates.hpp>`) uses the hit's
triangle. Multi-hit, asynchronous requests and the other renderers are described in
[picking_system.md](picking_system.md).

## Weighted blended OIT

`RenderConfig::transparency = TransparencyMode::WeightedBlended` selects
`makeWeightedBlendedRenderGraph()` (opaque, sorted transparent, OIT accumulate,
OIT composite). `MeshRenderer` sends translucent meshes to
`categories::OitTransparent`; they are drawn depth-tested (not depth-writing) into an
RGBA16F accumulation target and an R16F coverage target and composited over the
view colour. The result is order independent and approximate (weights depend
on the distance from the eye in mm). Requirements: single-sampled target, device
with 2 colour attachments and RGBA16F/R16F targets; otherwise the engine logs one
warning and draws sorted. Custom renderers opt in by checking
`FramePrepareContext::oitRenderPassDescriptor()`. Volumes and CSG results join the same mode through
`FramePrepareContext::submitTranslucent()`; see [unified_transparency.md](unified_transparency.md).
