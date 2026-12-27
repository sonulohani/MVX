# Segmentation picking

Label maps are picked through the unified picking contract ([picking_system.md](picking_system.md)):
`SegmentationRenderer` is one more picker behind `IRenderer::pickHits`, so synchronous, hosted and asynchronous
picking, ordering, cancellation, coalescing and statistics are those of every other object.

```cpp
mvx::PickOptions o;
o.viewport = size;
o.pixel = cursor;
o.query.targets = mvx::PickTargets::Segmentation;     // part of All, not of the Geometry default
o.query.segmentation.policy = mvx::SegmentationPickPolicy::FirstVisible;
auto hits = engine.pickHits(engine.extract(scene), camera, o);
if (hits && !hits.value().empty())
    if (const auto* d = hits.value().front().as<mvx::SegmentationPickDetail>())
        use(d->labelId, d->name, d->patientPosition, d->sourceImageValue);
```

## Result

`PickHit`: `entity` (the segmentation), `position` (world), `distance`, `normal` (voxel face or slice plane, towards
the eye), `surface` (`Segmentation` or `SegmentationSlice`). `SegmentationPickDetail`:

| Field | Meaning |
|---|---|
| `labelVolume`, `labelId`, `previousLabelId` | the map, the exact id, and for boundaries the id on the other side |
| `name`, `color`, `opacity`, `metadata` | from the table as of the pick |
| `patientPosition`, `voxel`, `voxelIndex` | in the label map's grid; `voxelIndex` is the voxel the GPU read |
| `sourceVolume`, `sourceVoxel`, `sourceVoxelIndex`, `sourceImageValue` | in the segmented image (value in physical units, HU for CT); unset when outside it or unknown |
| `revision`, `tableRevision`, `policy` | what the answer was computed from |

## Slices

The pixel's ray is intersected with the plane, the point converted to patient space and then to the nearest label
voxel; the image value is sampled independently at the same world position.

| Case | Answer |
|---|---|
| Outside the map, or the plane is not hit | no hit |
| Background | no hit; with `includeBackground` a hit with `labelId` 0 |
| Hidden, non-pickable or fully transparent label | treated as background (`includeTransparent` keeps the last) |

## 3D

The pick shader walks the same voxels, in the same order, from the same ray as the renderer: every voxel the ray
passes through, once. There is no step size, so thin structures are not skipped. Labels that are hidden, non-pickable
or (unless `includeTransparent`) of opacity 0 are passed through; hidden entities, other layers, entities of opacity 0
and clip planes apply as when drawing.

| `SegmentationPickPolicy` | Hit |
|---|---|
| `FirstVisible` | entry into the first label region |
| `SpecificLabel` | entry into the first region of `labelId` |
| `FirstBoundary` | the first voxel face between two different (effective) labels; the labelled side is reported. Entering the map's box directly into a label is not a boundary |
| `AllRegions` | every run of one label, nearest first |

The position is the point where the ray enters the voxel.

### Several hits

The policies other than `AllRegions` give one hit per segmentation; `AllRegions` gives one per region, at most
`min(maxHits, maxRegions)` per segmentation. The engine orders all hits by distance and truncates to `maxHits`.

Overlapping maps: at the same depth the segmentation that is drawn on top comes first (render priority, then depth
order, then entity id). A segmentation wins over the volume it overlays at the same depth, and a mesh wins over both.

## Labels on volume hits

With `query.segmentation.annotateVolumeHits`, a `VolumePickDetail` of a volume or MPR hit gets `label`: the map over
that image (`sourceVolume`, or a segmentation on the same entity), the voxel, and the id and name there. Hidden or
non-pickable labels report id 0. This works without `PickTargets::Segmentation`.

## Asynchronous picks and revisions

Each pick uses the snapshot current when it is recorded and keeps it alive until answered, so updating or removing a
map while a pick is in flight is safe and the answer is consistent. To find out whether it is out of date:

```cpp
if (mvx::isStale(*detail, *labelLibrary)) { /* the voxels or the table changed, or the map is gone */ }
```

Nothing waits for the GPU. Picking reads back one texel triple per candidate; the map is never read back and no
voxel loop runs on the CPU. Uniform, target and readback buffers are pooled; each recorded pick creates one small
binding set per segmentation, as the other pickers do.

## Failure

If a queried map cannot be uploaded (3D texture limit, unsupported format), `Engine::pickHits` returns an error and a
`PickingSystem` result has status `Failed`, both with the reason, rather than an incomplete answer.

## Verification

`tests/segmentation/tst_segmentation_picking.cpp` compares the GPU answers with a brute force CPU reference (sampling
the ray every 0.01 mm, sharing no code with the shaders) for rotated, anisotropic maps in slices, orthographic and
perspective 3D, with Vulkan validation enabled. Where a ray clips a voxel corner for less than the sample step the
reference may name the neighbouring voxel of the same region.

## Performance

`mvx_bench segmentation` (Release, RTX 3050 Ti laptop, 1024 x 1024 view, 200 picks each, 512^3 `uint16` maps: 256 MiB
of texture). Columns as in [picking_system.md](picking_system.md).

| Scene | Sync round trip | CPU | GPU | Latency |
|---|---|---|---|---|
| 27 labels, 3D, first visible | 0.19 ms | 0.057 ms | 0.037 ms | 0.62 ms |
| 4096 labels, 3D, first visible | 0.18 ms | 0.065 ms | 0.030 ms | 0.63 ms |
| 4096 labels, all regions (16) | 0.58 ms | 0.066 ms | 0.36 ms | 0.64 ms |
| 4096 labels, ray finds nothing | 0.53 ms | 0.057 ms | 0.35 ms | 0.62 ms |
| 4 overlapping segmentations | 0.19 ms | 0.082 ms | 0.027 ms | 0.65 ms |
| Three MPR views, one pick each | 0.17 ms | 0.094 ms | 0.015 ms | 0.66 ms |
| Mesh (200k triangles) and labels | 0.31 ms | 0.071 ms | 0.14 ms | 0.64 ms |

The first pick of a map that nothing has drawn yet uploads it (about 135 to 200 ms for 256 MiB).

## Limitations

* One ray through the pixel centre.
* No streamed label maps, and therefore no resident-brick picking.
* At most 256 segmentations and 4096 result columns per pick.
