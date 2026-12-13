# Visualization primitives (`MVX::Annotation`)

Reusable building blocks for complete surgical screens. Each primitive is a plain ECS component, like
`MeshComponent`: add it to an entity, change it with `Scene::patchComponent`, hide the entity to hide the
primitive. Positions are patient/world millimetres (LPS); the entity transform places them.

| Component | Use | Qt Quick type |
|---|---|---|
| `PointViewComponent` | CT landmarks (disc, ring, cross, target; labels) | `PointView` |
| `LineViewComponent` | mechanical / anatomical axes (dashed, extended) | `LineView` |
| `PolylineViewComponent` | trajectories and contours | `PolylineView` |
| `PlaneViewComponent` | bone resection planes (fill, border, grid, normal) | `PlaneView` |
| `ArrowViewComponent` | directions and alignment | `ArrowView` |
| `TextViewComponent` | measurements, annotations; 3D anchored or HUD in a view corner | `TextView` |
| `PointCloudViewComponent` | probe-based mapping (colour or scalar + colormap) | `PointCloudView` |
| `ScalarFieldViewComponent` | surface distance heat maps with a colour-bar legend | `ScalarFieldView` |
| `TransformGizmoComponent` + `TransformGizmo` | implant positioning (translate / rotate / scale) | `TransformGizmo` |
| `OrientationMarkerComponent` | anatomical orientation (R/L, A/P, S/I) following the camera | `OrientationMarker` |
| `MeasurementViewComponent` | distance, angle, polyline length, area with value label | `MeasurementView` |
| `CrosshairViewComponent` + `CrosshairSync` | synchronized MPR navigation | `CrosshairView` |

## Using it

```cpp
EngineBuilder builder;
addAnnotations(builder);          // extractors + AnnotationRenderer (Qt Quick SceneWindows do this themselves)

PointViewComponent landmarks;
landmarks.add({-80, -70, 790}, "Femoral head");
scene.addComponent<PointViewComponent>(scene.createEntity("Landmarks"), landmarks);
```

Headers: `mvx/annotation/Views.hpp` (components), `Annotation.hpp` (`addAnnotations`), `TransformGizmo.hpp`,
`CrosshairSync.hpp`, `SurfaceDistance.hpp` (`surfaceDistances` for heat maps), `ViewProjector.hpp`
(project / unproject, rays), `Colormap.hpp`.

## Design

* All extractors produce one `AnnotationItem` (category *Annotation*, drawn after opaque and transparent geometry,
  inside the transparent / OIT / peeling passes) rendered by `AnnotationRenderer`. Extraction is incremental.
* Two pipelines: an instanced **capsule** pipeline (anti-aliased SDF segments of constant pixel width; points,
  lines, rings, dashes, the built-in 5x7 vector font and label plates are all capsules) and a **surface** pipeline
  (lit or unlit triangles: planes, arrowheads, gizmo handles, heat maps). No font files are needed.
* Sizes in pixels stay constant while the camera moves; sizes in mm are world sizes. Depth: `DepthMode::OnTop` or
  `Test` per primitive. Layers (`RenderLayerComponent`) and `RenderPropertiesComponent::renderPriority` apply.
* Geometry above 4096 elements (large heat maps, point clouds) is cached in static GPU buffers; smaller geometry
  uses per-frame arenas.
* Text characters: ASCII 32-126, the degree sign and the squared sign (UTF-8).

## Interaction

`TransformGizmo(scene, target)` turns pointer input into changes of the target's local transform:
`hover(proj, x, y)`, `beginDrag` (true when a handle was hit, so the click is not the camera's), `drag`, `endDrag`;
`ViewProjector::fromCamera(scene, camera, viewportSize)` provides `proj`. `CrosshairSync` keeps any number of
listeners (MPR views, a 3D `CrosshairViewComponent`, UI) in step.

## Examples

| Example | Shows |
|---|---|
| `mvx_native_annotations_viewer` | all primitives on a knee (GLFW + ImGui); gizmo drag, landmark and measure tools |
| `mvx_native_crosshair_mpr` | `CrosshairSync` between a 3D crosshair and axial / coronal / sagittal views |
| `mvx_example_annotations_viewer` | the same surgical screen declared in QML |

The knee landmarks, resection plane, probe samples and registration-error surface used by the annotation examples
come from `examples/common/KneePlan` (approximate demo data derived from the bone model extents, not an algorithm).

Tests: `tst_annotation_cpu` (geometry, extractors, gizmo math, sync, distances) and `tst_annotation_render`
(GPU pixel checks of every primitive, MSAA, layers, priorities, resource release).
