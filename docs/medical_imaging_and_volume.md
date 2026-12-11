# Medical imaging and volume rendering (Phase 6)

Three modules, each usable without the next:

| Module | Needs a GPU | Contents |
|---|---|---|
| `MVX::Imaging` | no | `PatientFrame` (LPS/RAS) and `convert`, `VolumeGeometry`, `ImageVolume`, `VolumeLibrary`, `WindowLevel`, phantoms |
| `MVX::Volume` | yes | `VolumeComponent`, `volumeExtractor()`, `VolumeRenderer` (DVR, MIP, slices), `TransferFunction`, `SlicePlane` |
| `MVX::Medical` | no | distances, angles, polygon areas, planes, ROI statistics, intensity profiles, threshold volumes, landmarks |

Options: `MVX_BUILD_IMAGING`, `MVX_BUILD_VOLUME` (needs Imaging), `MVX_BUILD_MEDICAL`
(needs Imaging); all default to ON. Loaders for DICOM and NIfTI are not part of this
phase: build an `ImageVolume` from decoded voxels.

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

Volumes join the **transparent queue**, so they sort with translucent meshes and
are depth-tested against the opaque pass. Layers (`RenderLayerComponent`),
priority and opacity (`RenderPropertiesComponent`) apply. MSAA targets work.

### Limitations

* Opaque geometry inside the volume does not occlude samples behind it: only the box
  faces are depth-tested. With the camera inside the box the depth test is off.
* One 3D texture per volume, no bricking or streaming; the device's 3D texture limit
  applies. Sizes above the limit fail with an error log and draw nothing.
* Ray steps are capped (about 3500 per ray), so very large volumes use a coarser
  step than requested.
* No isosurface mode, no label maps, no multi-volume fusion yet.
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
