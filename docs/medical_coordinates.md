# Coordinate systems, units and numeric conventions

These conventions are implemented and unit-tested in `MVX::Core`
(`mvx/core/Math.hpp`, `tests/core/tst_math`).

| Item | Convention |
|---|---|
| Unit | millimetres for all physical geometry |
| Angles | radians in the API (`degrees()`/`radians()` helpers); QML-facing APIs may use degrees and convert at the boundary |
| Handedness | **right-handed** world and patient frames |
| World axes | +X right, +Y up, +Z towards the viewer; camera looks along −Z |
| Vectors | column vectors; `p' = M · p` |
| Matrix storage | **column-major** `double[16]` (`m[col*4+row]`), identical layout to GLSL `mat4` and `QMatrix4x4` data |
| Composition | `world(child) = world(parent) · local(child)`; `A · B` applies B first |
| Quaternion | unit, `(w, x, y, z)`, Hamilton, `q·v·q⁻¹` rotates counter-clockwise about the axis seen from the tip |
| Transform | translation, rotation, scale, composed `T · R · S` |
| Precision | CPU doubles; conversion to `float` is explicit (`toFloat`) and happens at extraction |
| Projection | built as OpenGL-style (−1..1 clip z), then left-multiplied by `QRhi::clipSpaceCorrMatrix()` (Vulkan: Y flip, 0..1 depth) in `RenderView` |

## Medical frames

```mermaid
flowchart LR
    V["Voxel (i,j,k)"] -- "voxel→patient<br/>origin, spacing, direction" --> P["Patient / image space<br/>(LPS or RAS, mm)"]
    P -- "patient→world<br/>registration" --> W[World]
    W -- "inverse(camera world)" --> C[Camera]
    C -- "projection · clip-space correction" --> Clip[Clip space]
    Inst["Instrument / anatomy local"] -- "entity world transform" --> W
```

* **LPS** (DICOM): +x → patient Left, +y → Posterior, +z → Superior.
  **RAS** (NIfTI/Slicer): +x → Right, +y → Anterior, +z → Superior.
  LPS↔RAS is `diag(−1, −1, 1)`; it is a *proper* rotation (det +1, a 180° turn
  about Z), so it never flips handedness. `MVX::Imaging` exposes
  `convert(Vec3, from, to)` and `frameConversion()`.
* Voxel indices are never patient coordinates: `patient = origin + D·diag(spacing)·ijk`
  where `D` is the 3×3 direction-cosine matrix.
* Large patient coordinates in `float` lose precision; the camera-relative
  rebasing step (double world → float camera space) is applied at extraction.

The LPS/RAS and voxel→patient utilities live in `MVX::Imaging` (`CoordinateSystem.hpp`,
`VolumeGeometry.hpp`, tested in `tests/imaging`); see
[medical_imaging_and_volume.md](medical_imaging_and_volume.md).
