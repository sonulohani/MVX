# Depth peeling, MPR views and overlays (Phase 7)

## Depth peeling (exact translucent meshes)

`RenderConfig::transparency = TransparencyMode::DepthPeeling` renders translucent meshes (those routed to
`categories::Peeled`) in exact depth order, independent of draw order and without the sort artefacts of
blending or the approximation of weighted-blended OIT.

* The render graph becomes Opaque, Transparent, **DepthPeel** (`makeDepthPeelingRenderGraph`).
* `DepthPeelPass` renders the peeled category once per layer. Layer *n* keeps only fragments strictly behind the
  depth of layer *n-1* and in front of the opaque depth (both are sampled textures), so each layer holds the
  next-nearest surface per pixel. Layers are then composited far to near with premultiplied "over".
* `RenderConfig::depthPeelLayers` (1..8, default 4) bounds the number of translucent surfaces per pixel that are
  resolved exactly; anything deeper is dropped, which is the documented trade-off. The cost is one geometry pass
  per layer.
* Each layer keeps its own D32F depth texture. After peeling, ranged contributors (volumes, CSG) are drawn back to
  front as slabs between consecutive layer depths and composited with the layers; lines (`categories::Annotation`)
  are drawn last. See [unified_transparency.md](unified_transparency.md).
* Opaque depth is a `D32F` texture (the offscreen target's depth format changed from D24S8 for this reason).
* **Falls back to sorted blending, with a warning,** when the target is multisampled or has no depth texture.
* Needs `RenderConfig::sampleCount == 1`.

Tests: four layers match sorted blending for a stack of cubes, two layers drop the farthest one, and the MSAA
fallback is exercised; all with zero validation messages.

## Synchronized MPR views (`MprViewSet`)

`MprViewSet::create(scene, placement, handle, volume)` builds, as children of a placement entity, three views of
one volume: an orthographic camera, a slice `VolumeComponent` and a crosshair `LineOverlayComponent` each, on their
own render layer (`MprView::layerMask`). Render a view with its camera and `RenderOptions::layerMask`.

* Radiological convention: axial from the feet (patient left on the image right, anterior up), coronal from the
  front (patient left on the right, superior up), sagittal from the patient's left (posterior on the right,
  superior up). LPS and RAS volumes are both handled.
* The crosshair, window/level and transfer function are shared; `scroll(axis, mm)` moves the plane along its
  normal, `setCrosshair` clamps into the volume box, `setZoom` is per view.
* `patientFromPixel` / `pixelFromPatient` / `setCrosshairFromPixel` give the exact mapping for mouse interaction.
* Planes are anatomical (patient axes), not oblique and not tied to the voxel grid.

## Line overlays (`LineOverlayComponent`)

Screen-space-width segments in the entity's local space, drawn after meshes and volumes of the same layer
(priority 100, no depth test, straight alpha). Used for the MPR crosshairs; also suitable for measurement
polylines (`addPolyline`) and planning guides. One instanced draw per overlay entity.

## Large volumes

`VolumeRenderer` box-averages a volume down by the smallest integer factor that fits the device's texture limit
and the optional `setMaxTextureDimension` / `setMaxTextureBytes`, logs a warning, and keeps correct placement
(the downsampled geometry is used for all matrices; `ImageVolume::downsampled`). `downsampleFactor(handle)`
reports the result. Resolution drops; nothing is streamed here (for full resolution see [volume_streaming.md](volume_streaming.md)).

## Not included

* A-buffer / per-pixel linked lists (needs capability gating and storage buffers in the fragment stage).
* GPU CSG as a general feature: see [gpu_csg.md](gpu_csg.md) for the image-based preview.
* Oblique/curved MPR (streamed volumes: see [volume_streaming.md](volume_streaming.md)), a Qt Quick wrapper for volume and MPR views.
