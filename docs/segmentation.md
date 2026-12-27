# Segmentation label maps

`MVX::Segmentation` (`MVX_BUILD_SEGMENTATION`, on by default; needs `MVX_BUILD_VOLUME`) holds label maps, draws them
in slices and in 3D, and picks them on the GPU. It uses no Qt. Picking: [segmentation_picking.md](segmentation_picking.md).
Decision record: [ADR-0016](adr/0016-segmentation-label-maps.md).

## Data model

| Type | Role |
|---|---|
| `LabelVolume` | immutable 3D grid of `uint8`, `uint16` or `uint32` ids on a `VolumeGeometry` |
| `LabelVolumeHandle` | typed handle (Core) |
| `LabelVolumeLibrary` (`ILabelVolumeProvider`) | owns maps and their tables; thread-safe snapshots |
| `SegmentationLabel`, `LabelTable` | per id: name, colour, opacity, visibility, pickability, free-form metadata |
| `SegmentationComponent` / `SegmentationItem` | draws a map in a scene: slice or 3D, filled or outlines |
| `SegmentationMprOverlay` | the same map on the three planes of an `MprViewSet` |

Id 0 is background. An id that the table does not list is visible, pickable and opaque, with the colour
`defaultLabelColor(id)`.

```cpp
auto library = std::make_shared<mvx::LabelVolumeLibrary>();
mvx::LabelTable table;
table.set({1, "liver", {0.8f, 0.3f, 0.2f}, 0.6f});
auto map = mvx::LabelVolume::create(geometry, voxels);            // std::vector<std::uint8_t / uint16_t / uint32_t>
auto handle = library->add(map.value(), table);

builder.addExtractor<mvx::SegmentationComponent, mvx::SegmentationItem>(mvx::segmentationExtractor())
       .addRenderer(std::make_unique<mvx::SegmentationRenderer>(library, volumeLibrary));  // second: optional

mvx::SegmentationComponent c;
c.labels = handle.value();
c.sourceVolume = ct;                       // optional: the segmented image
scene.addComponent<mvx::SegmentationComponent>(entity, c);
```

A snapshot (`LabelSnapshot`) is an immutable map plus an immutable table, each with a revision. `update()` replaces
the voxels, `setLabel()` / `setLabels()` / `removeLabel()` the table. Frames and picks in progress keep the snapshot
they started with.

## Coordinates

A label map has its own dimensions, spacing and orientation; it need not share the source image's grid.

| Space | Meaning |
|---|---|
| Label voxel | continuous, centres at integers; voxel `i` covers `[i - 0.5, i + 0.5)` |
| Patient (mm) | the map's `VolumeGeometry`, converted to the source image's frame (LPS / RAS) when `sourceVolume` is set |
| World | entity world transform x patient |
| Source voxel | the image's own grid, reached through world space |

The entity's world transform places the map. To register a map against its image, give the two entities different
transforms. The image's transform is taken from, in this order: a `VolumeComponent` of `sourceVolume` on the same
entity; one with the same world transform; the only placement the image has in the view. If it is drawn in several
other places (for example side by side), none is guessed and the image is assumed registered with the map. Put image
and labels on one entity when you lay several copies out.

## Drawing

* **Slice** (`mode = Slice`, `slice` in patient space): any plane, so axial, coronal, sagittal and oblique. `Filled`
  blends each label's colour with its opacity; `Boundary` draws outlines `boundaryWidthPixels` wide.
* **3D** (`mode = Volume`): front-to-back compositing along every view ray. In `Filled` style a label's opacity is what
  5 mm of it covers; in `Boundary` style each region entered contributes its opacity once, which gives surfaces.
  `shaded` lights them with a normal from the neighbouring voxels.
* `highlightedLabel` brightens one label (and outlines it on slices). `opacity` scales the whole map; 0 hides it.
* Ids are only ever read with `texelFetch`: they are never filtered or interpolated.

A segmentation is a ranged translucent contributor like a volume ([unified_transparency.md](unified_transparency.md)):
opaque meshes occlude it, translucent meshes interleave per the `TransparencyMode`, clip planes and layers apply. It
is drawn just after its source image and composites **over** it; its samples are not interleaved with those of a
direct volume rendering of the image. Segmentation-only display is leaving the image out (or hiding it).

## GPU resources

| Resource | Format | When |
|---|---|---|
| Label texture | `R8_UINT`, `R16_UINT` or `R32_UINT` 3D | once per voxel revision, shared by all views of a device |
| Occupancy texture | `R8_UINT`, one texel per 8^3 voxels | with it; lets rays skip empty blocks |
| Palette | storage buffer, one 32 byte entry per listed label | on a table change; voxels are not re-uploaded |

`SegmentationRenderer::textureUploads()` and `residentLabelVolumes()` report them, and they count in
`GraphicsContext::trackedGpuBytes()`. A map that exceeds the device's 3D texture limit (or whose format the device
cannot sample) is not drawn, an error is logged and picks of it fail with that message
(`SegmentationRenderer::supports`). It is never downsampled: that would change ids at boundaries.

## Threading

`LabelVolumeLibrary` may be used from any thread. Extraction runs on the scene's thread, rendering and picking on the
render thread, as for every renderer ([threading_model.md](threading_model.md)).

## Qt Quick

With segmentation built, `MVX::QtQuick` also registers:

* `LabelVolume`: a label map with its image in a `Session` (one per session), the three planes and the 3D entity,
  shared `crosshair`, `selectedLabel`, `boundaryOnly`, `overlayOpacity`, `imageVisible`, and `labels`, a
  `SegmentationLabelModel` whose name, colour, opacity, visibility and pickability are editable. Data is set from C++
  with `LabelVolumeSource::setData(image, labels, table)`.
* `SegmentationView`: a `SceneWindow` showing one plane or the 3D view. Hovering fills `inspection`; a click selects
  the label and, on a plane, moves the crosshair (`selected` signal). The wheel scrolls planes.

```qml
Session { id: session }
LabelVolume { id: labels; objectName: "labels"; session: session }
SegmentationView { labelVolume: labels; orientation: SegmentationView.Axial }
```

Components add their renderers with `Session::addEngineExtension`, which leaves `setEngineSetup` to the application.
`SceneWindow` has two protected hooks, `configureView` and `configurePick`, for views with their own camera, layers or
pick options.

## Extending

* Another source of maps: implement `ILabelVolumeProvider`.
* Another renderer of them: it is an ordinary `IRenderer` over `SegmentationItem`.
* Annotating other renderers' hits with labels: `IRenderer::pickPostProcessor`.

## Limitations

* No streamed (bricked) label maps: a map must fit in one 3D texture and in GPU memory. The GPU memory budget does
  not evict it.
* An edit uploads the whole map again; there are no partial updates.
* Overlapping 3D segmentations are composited one after the other, not sample by sample.
* No surface meshes are extracted from labels; 3D rendering shows voxel faces.
* The Qt Quick `LabelVolume` needs a source image and shows the labels (not the image) in 3D.
* Loading label files uses the image loaders (NRRD, NIfTI, DICOM) and a conversion to integers in your code; DICOM
  SEG objects are not read.

## Examples

`examples/native/segmentation_viewer` (`report` prints fixed picks) and `examples/qtquick/segmentation_viewer`, both
on `makeSegmentedPhantom()`: a CT with liver, spleen, kidneys, vertebra and a lesion with id 70000.
