# Volume streaming

Volume streaming shows a 3D volume that does not have to fit the GPU (or host memory): only the *bricks* the
current view needs are loaded, uploaded and kept in a fixed-size GPU cache. It is for large CT, MRI and
microscopy data, where the full-resolution voxels exceed VRAM.

Whole-volume rendering (`VolumeRenderer`) is unchanged and remains the right choice for volumes that fit. It
box-averages an oversized volume down until it fits; streaming keeps the full resolution where you look.

## Pieces

| Piece | Module | Role |
| --- | --- | --- |
| `BrickLayout`, `BrickKey` | `MVX::Imaging` | How a volume is cut into a pyramid of cubic bricks |
| `IBrickSource` | `MVX::Imaging` | Supplies bricks on demand: **the extension point** for files, bricked formats, network services |
| `ImageVolumeBrickSource` | `MVX::Imaging` | Streams an in-memory `ImageVolume` (for example from NRRD). Knows every brick's value range |
| `FunctionBrickSource` | `MVX::Imaging` | A volume defined by a function, evaluated per brick; can be far larger than memory |
| `BrickedVolumeLibrary` | `MVX::Imaging` | Thread-safe store of sources behind `BrickedVolumeHandle`s |
| `BrickStreamer` | `MVX::Volume` | CPU half: view-dependent brick selection, loader threads, cache slots, page table. No GPU code |
| `StreamedVolumeComponent` / `Item` | `MVX::Volume` | Scene component and its render-side item |
| `StreamingVolumeRenderer` | `MVX::Volume` | GPU half: brick atlas, page table, ray marching |
| `StreamingControl` | `MVX::Volume` | Settings in, statistics out, shared with the application |

## Using it

```cpp
auto library = std::make_shared<BrickedVolumeLibrary>();
auto control = std::make_shared<StreamingControl>();

auto source = ImageVolumeBrickSource::create(volume, /*brickSize*/ 64);     // or your own IBrickSource
BrickedVolumeHandle handle = library->add(source.value()).value();

builder.addExtractor<StreamedVolumeComponent, StreamedVolumeItem>(streamedVolumeExtractor())
       .addRenderer(std::make_unique<StreamingVolumeRenderer>(library, control));

StreamedVolumeComponent c;
c.volume = handle;                      // same look controls as VolumeComponent
scene.addComponent<StreamedVolumeComponent>(entity, c);

StreamingSettings s = control->settings();
s.cacheBytes = 256ll << 20;             // the VRAM the volume may use
control->setSettings(s);                // any thread, any time
```

`control->stats()` reports what is resident, pending and skipped, how much the cache holds against the full
volume, and the LOD bias the view had to be coarsened to.

In Qt Quick, `SceneWindow` honours `FrameStats::redrawRequested`: while bricks stream in, the renderer asks for
further frames, so the picture sharpens without any input. Hosts that render on demand should do the same.

Writing a source: implement `info()` and `readBrick()`. `readBrick` returns a brick's `slotDim()`³ voxels (the
`brickSize`³ interior plus one voxel of border, clamped at the edge) of the requested pyramid level. Level L
voxels average 2^L-sized blocks of level 0, and level dimensions are `ceil(dims / 2^L)`, the same grid as
`ImageVolume::downsampled(2)` applied L times. It is called from loader threads, so it must be thread-safe and
may block. If cheap, also implement `brickRange()`; see *Empty space* below.

## How it works

**Pyramid and bricks.** Level 0 is the full volume; each level halves every axis until one brick covers it.
Bricks are 64³ by default (8–254), stored with a 1-voxel border so trilinear filtering never needs a second brick.

**Choosing bricks.** Each frame `BrickStreamer` treats the pyramid as an octree and cuts it where a brick's voxels
are about one pixel wide, measured at the brick's nearest point to the camera. Perspective and orthographic
cameras both work (`StreamView::pixelScale`). Bricks outside the view frustum are dropped, and in slice mode only
bricks the plane cuts are needed. `lodBias` > 1 trades detail for fewer bricks.

**Fitting the cache.** If the cut would need more bricks than the cache has slots, the whole cut is coarsened
(bias × 1.4 per step) until it fits. The cache therefore never overflows, whatever the volume size. Slots are
recycled least-recently-used; bricks on screen and the root are never evicted.

**Progressive display.** Until a wanted brick has loaded, its place shows the best resident coarser brick; the
root (a single, coarsest brick) is loaded first, so something appears at once and sharpens as bricks arrive.
Uploads per frame are capped (`uploadsPerFrame`), which bounds the per-frame cost.

**Empty space.** Bricks the transfer function makes invisible are never uploaded and cost no slot. With a source
that implements `brickRange()` (`ImageVolumeBrickSource` does) they are not even loaded. Without ranges, a brick is
read once to discover it is empty (loader threads, no slot); when the budget forced the view to coarsen, the next
finer level of bricks is loaded as probes so that the discovered emptiness can refine the view again. Changing the
transfer function or window re-evaluates this.

**On the GPU.** One 3D *atlas* texture holds the resident bricks (near-cubic grid of slots, at most 2048 texels
per axis). A second 3D texture, the *page table*, has one RGBA8 texel per level-0 brick cell:
`(slot x, slot y, slot z, level + 1)`, with `a = 0` meaning no data. The fragment shader finds the brick for a
sample position with one `texelFetch`, converts the position to voxels of that brick's level and samples the atlas
with hardware linear filtering. Where the page table says no data, the ray skips to the end of that cell. Only
changed page table slices and newly arrived bricks are uploaded.

Everything but the final upload and draw is on the CPU, in `BrickStreamer`, which has no GPU dependency and is
unit-tested without a device (`tests/volume/tst_brick_streamer.cpp`).

## Limitations

* **Source data is not compressed or prefetched.** Only `ImageVolumeBrickSource` and `FunctionBrickSource` ship; a
  source reading a file or a bricked format is application code (see `IBrickSource`). For a file, precompute the
  pyramid: building a coarse brick from full-resolution data on the fly reads a large part of the file.
* **`ImageVolumeBrickSource` saves VRAM, not host memory**: the pyramid is built in memory up front.
* Resolution steps between neighbouring bricks of different levels are visible; there is no blending.
* The cut is chosen from the nearest point of each brick, so large distant bricks may be finer than necessary.
* Same as `VolumeRenderer`: opaque geometry inside the volume does not occlude samples behind it, and with the
  camera inside the box the depth test is off.
* One cache per engine (per `SceneWindow`) and volume. Several views rendered by one engine share a cache and
  re-plan for each view in turn.
* Page table: one texel per level-0 brick, at most 2048 per axis (so 131072 voxels per axis with 64³ bricks).
* Volumes larger than 2³² voxels are accepted by `FunctionBrickSource` (`VolumeGeometry::validate` takes the
  limit); in-memory `ImageVolume`s keep the old limit.
* Not included: oblique MPR reformatting across levels, label maps, multi-volume fusion.

## Example

`examples/streaming_viewer` (needs `MVX_BUILD_QTQUICK`) shows a synthetic CT of 4096³ voxels (128 GiB at full
resolution, generated brick by brick and never in memory), a 1024³ version, or any NRRD file, through a cache of
a few hundred MiB or less. Orbit, pan and zoom: finer bricks stream in where you look. Sliders set the GPU cache,
the LOD bias and the upload budget; the panel shows resident bricks per level, bricks skipped as invisible,
pending loads, evictions and when the view had to be coarsened to fit.

`mvx_example_streaming_viewer [file.nrrd] [--dataset 0|1|2] [--cache MiB] [--grab out.png]`

## Tests

* `tst_bricks` (CPU): layout, brick contents and borders, pyramid levels, ranges, function source, library.
* `tst_brick_streamer` (CPU): LOD choice, cache limits and coarsening, eviction, empty-space skipping and discovery,
  culling, slice slabs, upload budget and data, page table dirty tracking, failed reads.
* `tst_streaming` (GPU): the streamed image matches the whole-volume renderer (DVR, MIP, slices); a cache far
  smaller than the volume still renders; invisible bricks are never streamed; settings changes; eviction and
  re-streaming give the same image; no validation messages.
