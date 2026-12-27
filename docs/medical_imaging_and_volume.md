# Medical imaging and volume rendering (Phase 6)

Three modules, each usable without the next:

| Module | Needs a GPU | Contents |
|---|---|---|
| `MVX::Imaging` | no | `PatientFrame` (LPS/RAS) and `convert`, `VolumeGeometry`, `ImageVolume`, `VolumeLibrary`, `WindowLevel`, phantoms, `loadNrrd`, `loadNifti`, `loadDicomSeries` |
| `MVX::Volume` | yes | `VolumeComponent`, `volumeExtractor()`, `VolumeRenderer` (DVR, MIP, slices), `TransferFunction`, `SlicePlane` |
| `MVX::Medical` | no | distances, angles, polygon areas, planes, ROI statistics, intensity profiles, threshold volumes, landmarks |

Options: `MVX_BUILD_IMAGING`, `MVX_BUILD_VOLUME` (needs Imaging), `MVX_BUILD_MEDICAL`
(needs Imaging); all default to ON. `MVX_ENABLE_NIFTI` and `MVX_ENABLE_DICOM` (ON) build
the NIfTI and DICOM loaders into Imaging. Together with NRRD they are described below;
for any other format, build an `ImageVolume` from decoded voxels.

## Coordinates

`VolumeGeometry` follows [medical_coordinates.md](medical_coordinates.md): voxel
`(i,j,k)` is centred on integer indices, `patient = origin + D·diag(spacing)·ijk`,
and the box spans index -0.5 .. dims-0.5. `validate()` rejects non-positive dims or
spacing and direction cosines that are not unit, orthogonal and right-handed.
`patientToTextureMatrix()` maps patient mm to 3D texture coordinates (voxel centres
at `(i+0.5)/n`) and is what the renderer uses. `convertedTo(frame)` re-expresses a
grid in the other frame (x and y flip, a proper rotation).

## ImageVolume

Immutable, shared as `shared_ptr<const ImageVolume>`. Voxel types: `UInt8`, `Int16`,
`UInt16`, `Float32`, with `rescaleSlope`/`rescaleIntercept` so
`value = stored * slope + intercept` (Hounsfield units for CT). `create()` checks
size, geometry and finiteness. `sample(patientPoint)` is a trilinear lookup in
physical values (nullopt outside the box; the half-voxel margin clamps).

## NRRD files

`loadNrrd(path)` / `readNrrd(bytes)` (`<mvx/imaging/NrrdIo.hpp>`) read a 3D scalar
volume from a [NRRD](https://teem.sourceforge.net/nrrd/format.html) file: `.nrrd` or a
`.nhdr` header with one detached data file; `raw`, `gzip` and `ascii` encodings, both
byte orders, `byte skip` / `line skip`, and the usual sample types. `space directions`
and `space origin` become the `VolumeGeometry` (direction vectors are split into
direction cosines and spacing; `left-posterior-superior` and `right-anterior-superior`
spaces map to `PatientFrame::LPS` / `RAS`).

uint8, int16, uint16 and float32 files keep their type. Anything else is converted to
the smallest lossless voxel type: a CT stored as `double` Hounsfield units that are all
integers becomes `Int16` (a quarter of the memory), otherwise `Float32`.

The reader is self-contained: the gzip decoder is a small private DEFLATE
implementation (CRC-32 and size are verified), so there is no zlib or ITK dependency.
ITK's NRRD reader was the reference for the header semantics, but pulling in ITK for
one file format would dominate the build. Not supported: bzip2/hex encodings, `data
file` lists, data that is not three-dimensional.

## NIfTI files

`loadNifti(path)` / `readNifti(bytes)` (`<mvx/imaging/NiftiIo.hpp>`) read NIfTI-1 and
NIfTI-2 single files, `.nii` or `.nii.gz` (gzip is detected from the content, with the
same private decoder as NRRD). Both byte orders, every real scalar datatype, and
`scl_slope` / `scl_inter` (carried as `rescaleSlope` / `rescaleIntercept`). Voxel types
follow the NRRD rule: uint8, int16, uint16 and float32 stay, the rest are narrowed
losslessly or become float32.

Geometry uses the sform when `sform_code > 0`, otherwise the qform, otherwise plain
`pixdim`; the world space is RAS+, so the volume is `PatientFrame::RAS`. Metre and micron
units are converted to millimetres. The affine's columns become direction cosines and
spacing; a sheared affine is rejected. Many NIfTI files are stored left-handed (a negative
determinant, e.g. LAS storage), which `VolumeGeometry` does not allow. The loader reverses
the first axis in that case, so every voxel keeps its patient position and only the memory
order changes. A time series (4D) loads its first volume; `.hdr`/`.img` pairs, complex and
RGB data are not supported.

## DICOM series

`loadDicomSeries(directory)` (`<mvx/imaging/DicomIo.hpp>`) assembles the image files of one
series into a volume and returns it with a `DicomSeriesInfo` (UIDs, modality, description,
series number, image count). `listDicomSeries(directory)` tells the series of a folder
apart (a folder often holds several: localizer, scout, reformats); with more than one
series present, `loadDicomSeries` fails until `DicomLoadOptions::seriesInstanceUid` picks
one. `loadDicomFiles(paths)` takes an explicit file list, `recursive` descends into
sub-folders. Files that are not DICOM images (a DICOMDIR, reports) are ignored whatever
their name.

Slices are ordered by their position along the normal of `ImageOrientationPatient`, never
by file name or instance number, and the result is an LPS volume with the first slice at
the origin. `RescaleSlope` / `RescaleIntercept` stay on the volume (CT keeps its Hounsfield
mapping); if they differ between slices the volume is converted to float32 physical values.
The reader refuses what it cannot represent instead of guessing: non-uniform slice spacing
(more than 1% apart), two slices at one position, gantry tilt, different sizes, pixel
formats or orientations within a series, multi-frame (enhanced) objects, colour images,
MONOCHROME1, 32-bit pixels, and compressed transfer syntaxes (JPEG, JPEG 2000, RLE,
deflate). The error names the file and the reason. Uncompressed implicit VR little endian,
explicit VR little endian and the retired explicit VR big endian are supported; headers are
parsed with a small built-in reader that skips sequences, and only the first part of each
file is read while scanning a folder.

Neither loader needs DCMTK, ITK or zlib, for the reason given under NRRD. A decoder for
compressed DICOM would be the case for such a dependency; it is not built.

## Rendering

Place a volume by giving an entity a `VolumeComponent`; the entity's **world
transform maps patient space (mm) to world space**. Register once per engine:

```cpp
auto library = std::make_shared<VolumeLibrary>();
builder.addExtractor<VolumeComponent, VolumeItem>(volumeExtractor())
       .addRenderer(std::make_unique<VolumeRenderer>(library));
```

`VolumeRenderer` uploads each volume to a 3D texture once per library revision
(`R8`, `R16`, `R32F`; `Int16` is biased to unsigned), draws the volume box, and
ray-marches in the fragment shader:

* **Dvr**: front-to-back compositing through a 256-entry RGBA transfer function,
  early termination at 99 % opacity, opacity corrected for the step size (opacity
  means "per smallest voxel"), optional gradient shading.
* **Mip**: maximum windowed value along the ray, coloured by the transfer function.
* **Slice**: one plane (`SlicePlane`, patient space; any orientation, so oblique MPR
  works). `SlicePlane::alongVoxelAxis` gives the axial/coronal/sagittal stack.

`WindowLevel` selects which physical range maps to the transfer function's 0..1
domain. Presets: soft tissue, lung, bone, brain. `TransferFunction` is piecewise
linear (`grayscale`, `opaqueGrayscale`, `heat`, or your own points).

Volumes are ranged translucent contributors of the unified transparency system
([unified_transparency.md](unified_transparency.md)): the ray stops at opaque scene depth, and translucent
meshes interleave per the selected `TransparencyMode`. Layers (`RenderLayerComponent`),
priority and opacity (`RenderPropertiesComponent`) apply. MSAA targets work.

### Limitations

* Under `Sorted` a volume is one object, so a translucent mesh inside it is drawn wholly over or under it; use
  `DepthPeeling` for exact interleaving.
* One 3D texture per volume, no bricking; the device's 3D texture limit
  applies. Sizes above the limit fail with an error log and draw nothing. For volumes that
  do not fit, use the streaming renderer: [volume_streaming.md](volume_streaming.md).
* Ray steps are capped (about 3500 per ray), so very large volumes use a coarser
  step than requested.
* No isosurface mode and no multi-volume fusion yet. Label maps are drawn and picked by `MVX::Segmentation`
  ([segmentation.md](segmentation.md)).
* No Qt Quick wrapper yet: use `Session::setEngineSetup` to add the renderer and
  create `VolumeComponent` entities in the session scene.

## Medical utilities

Pure CPU, in patient mm. `sphereStatistics` and `thresholdVolumeMm3` read physical
values, so an ROI mean over bone in a CT is in HU and a threshold volume is in mm³.
`intensityProfile` returns NaN outside the volume. `Landmark` carries its frame and
`convertLandmarks` / `landmarkVoxel` map between frames and to voxel indices.

## Example

`examples/volume_viewer` renders a phantom as DVR, MIP, axial and coronal slices into
one PNG and prints an ROI mean and bone volume.

`examples/nrrd_viewer` (needs `MVX_BUILD_QTQUICK`) loads `examples/assets/sample_volume.nrrd`
on a worker thread and shows it in four `SceneWindow`s, each with its own `Session`: a 3D
view (DVR with bone / soft-tissue / lung looks, or MIP) and the axial, coronal and sagittal
slices with a shared crosshair. A slider under each slice scrolls it (the mouse wheel does too);
two more set the window level and width. `mvx_example_nrrd_viewer [volume] [--grab out.png]`.
Despite the name it opens NRRD, NIfTI (`.nii`, `.nii.gz`) and DICOM (a directory; the
largest series when there are several). `mvx_native_nrrd_viewer` is the GLFW counterpart.
Choosing a loader from the path is done by a small header, `examples/common/VolumeFile.hpp`:
that is application policy, so the library keeps one loader per format.

`examples/volume_info` is a console tool that needs no GPU:
`mvx_example_volume_info <volume | dicom-directory> [--series UID] [--recursive] [--no-preview]`
lists the series of a DICOM folder, prints dimensions, spacing, patient-space placement and
value range, and draws the middle slice as ASCII. It is the shortest example of using the
three loaders.

`examples/streaming_viewer` (needs `MVX_BUILD_QTQUICK`) streams a volume through a small GPU brick cache:
a procedural 4096³ CT phantom (128 GiB, never in memory), a 1024³ one, or an NRRD file. See
[volume_streaming.md](volume_streaming.md).
