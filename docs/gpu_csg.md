# GPU constructive solid geometry (image-based preview)

`MVX::Csg` renders an interactive **cut / paint preview**: a base mesh, minus the union of subtract tools, with
paint tools colouring what is left. Everything happens per pixel on the GPU for the current view, so moving a
tool, a parent or the camera needs no remeshing and no mesh upload. The result is shaded, depth-bearing
surfaces, not a mesh.

Out of scope: mesh export, volume or collision queries, union, intersection and chained Boolean trees (a tool
cannot target a tool).

## Scene model

An operand is an entity with a `MeshComponent` and a `CsgComponent` (and, optionally, `MaterialComponent`,
`RenderPropertiesComponent`, `RenderLayerComponent`, the usual visibility flag and the scene hierarchy):

| Field | Meaning |
|---|---|
| `role` | `Base`, `Subtract` or `Paint` |
| `instanceId` | bases: unique, non-zero. Tools: optional (needed only to be a `parentId`) |
| `targetId` | tools: the base they affect. Forward references are fine |
| `parentId` | placement: world = resolved world of that operand * own scene world. Independent of `targetId`; forward references and chains are resolved, cycles are rejected |
| `surfaceMode` | base: `Front` (nearest), `FrontAndBack` (nearest and farthest), `All` (nearest `maxLayers`) |
| `colorCutFaces` | subtract tool: its cut faces use the tool's diffuse colour (default: the base colour) |
| `paintInside` | paint tool: also show the tool's interior inside the remaining solid, translucent, ALL mode |

Colour is the material `baseColor`. Opacity, ambient, diffuse, specular and shininess come from the **base**
material (`opacity = material.opacity * renderProperties.opacity`). A base that is invisible or has zero opacity
is hidden; an invisible tool is inactive (neither is an error). A base without active tools still renders.
Subtraction takes precedence over paint; cut faces keep the base/tool colour (paint colours surviving base
surfaces). Which of several overlapping paint tools wins is unspecified.

Limits: 15 tools per base, 8 bases and 32 operands per view. `CSGVisualizer.maxLayers` 1-32 (default 4),
`fragmentsPerPixel` 1-64 (default 16).

**Input requirements.** Operand meshes must be closed, manifold, outward oriented and free of
self-intersections. `validateCsgMesh` checks the first three (vertices are welded by position, so STL triangle
soup is fine; collapsed triangles such as UV-sphere poles are ignored); self-intersections are not detected.
Missing normals are generated when the mesh is uploaded. The camera must be outside every operand (parity starts
at the eye).

**Invalid operands** (unknown target, duplicate or missing id, parent cycle, open or inverted mesh, over a limit)
are dropped, described in `SceneRenderData::diagnostics`, logged by `CsgRenderer`, and shown by
`SceneWindow.sceneError` in Qt Quick. The scene update continues.

## Using it

C++ (`Csg` module; the engine needs the extractor, the renderer and the graph):

```cpp
builder.setMeshProvider(library)
       .addSceneExtractor(csgSceneExtractor(library))
       .addRenderer<MeshRenderer>()
       .addRenderer<CsgRenderer>()
       .setRenderGraph(makeCsgRenderGraph());
scene.addComponent<CsgSettingsComponent>(scene.createEntity("settings"), {4, 16});
```

The extractor removes operands from the ordinary mesh list, so `MeshRenderer` does not draw them.

Qt Quick: `SceneWindow` always registers the CSG extractor/renderer/graph (free while the scene has no operands).

```qml
Session { id: session }
MeshView { session: session; csgRole: MeshView.Base; instanceId: 1; shape: MeshView.Box
           size: Qt.vector3d(40, 40, 40); color: "tomato"; surfaceMode: MeshView.All; opacity: 0.6 }
MeshView { session: session; csgRole: MeshView.Subtract; targetId: 1; colorCutFaces: true; color: "seagreen"
           shape: MeshView.Sphere; size: Qt.vector3d(30, 30, 30); position: Qt.vector3d(10, 0, 20) }
SceneWindow { session: session
    CSGVisualizer { maxLayers: 8; fragmentsPerPixel: 24 }
    onSceneErrorChanged: console.warn(sceneError) }
```

Settings and resolved operands travel in the scene snapshot (`CsgSnapshot` inside `SceneRenderData`) to the render
thread; `CSGVisualizer` stores its settings in a `CsgSettingsComponent` on its own entity.

## Algorithm

1. **Extraction** (`resolveCsgScene`): bind tools to bases, compose parent transforms, validate meshes (cached per
   mesh revision), enforce limits, collect diagnostics.
2. **Collect** (`CsgCollectPass`, after the opaque pass): every operand is drawn with both faces, depth-tested
   (no depth write, no colour) against ordinary opaque geometry, with `early_fragment_tests`. The fragment shader
   appends a 16-byte record `{view depth, depth, octahedral normal, operand + base}` to the pixel's list in a
   storage buffer with `atomicAdd`. One draw per operand with `firstInstance` selecting the uniform slot, so the
   descriptors are bound once (QRhi records a barrier inside the pass when storage buffers are rebound).
3. **Resolve** (`CsgResolvePass`, a full-screen draw): per pixel the records are sorted by depth; crossings
   closer than `max(1e-3 mm, 2e-6 * depth)` are one event. Each base tracks the inside state of its operands by
   parity and emits a result surface whenever membership in the remaining solid (`base && !any subtract`) changes:
   the base's own surface (painted if inside a paint tool) or the cut face of the subtract tool (normal flipped).
   The base's surface mode keeps its surfaces (an opaque base keeps only the nearest). Paint-inside surfaces are
   added in ALL mode. Surfaces of all bases are merged by depth, everything behind the first opaque surface is
   dropped, and the stack is composited back to front with the base material's lighting (two-sided).
   * Pixels whose stack ends in an opaque surface are drawn first (depth writes, no blending), then ordinary
     translucent meshes, then the translucent stacks (blended, no depth write).
   * The stack is depth-tested as **one fragment** (its nearest surface) against ordinary meshes.
4. The second resolve resets the per-pixel counters, so no per-frame clear is needed. Overflow counters are read
   back asynchronously (`CsgRenderer::overflow()`) and logged.

## Storage limits

Per pixel: 4 bytes of counter plus `fragmentsPerPixel` records. The total is capped at **256 MiB**
(`csgPlanCapacity`): larger views get fewer fragments per pixel (a 1920x1080 view fits 7), and a view that cannot
fit even one is not drawn (error logged). At most **12 result surfaces** per pixel are kept (the nearest ones;
`maxLayers` is limited to 12). Overflow is reported, never silent: crossings that do not fit are dropped by
whichever arrives last, so affected pixels can be wrong. `CsgOverflowStats`: `droppedFragments`,
`overflowPixels`, `truncatedPixels`.

## Picking

`Engine::pick`, `pickPoint` and `pickHosted` see CSG results: the answer is what is **visible** at the pixel after
subtraction and the depth test against ordinary meshes (nearest wins; on a tie the ordinary mesh wins, as in
rendering). The same layer mask applies; invisible tools are inactive and hidden or zero-opacity bases are not
pickable. Operand meshes are never reported as ordinary meshes.

`PickHit` (all new fields are additive; `PickHit{entity, position}` still compiles):

| Field | CSG meaning |
|---|---|
| `entity` | always the **base** entity, also for cut faces and painted surfaces |
| `surface` | `CsgBase` (untouched base surface), `CsgCutFace` (face created by a subtract tool), `CsgPaintInterior` (a paint tool's translucent interior, `paintInside`), `Mesh` for ordinary meshes |
| `tool` | the subtract tool of a cut face, the paint tool of a painted base surface or paint interior, otherwise null |
| `position` | world point on the **result** surface (a cut face reports a point on the cut face, not on the base surface behind it) |
| `normal`, `hasNormal` | world-space unit normal of the result solid, pointing out of it (cut faces face into the cavity, i.e. the tool's flipped normal); only set for CSG hits |

With translucent bases, or several bases, the hit is the **nearest result surface** (the first layer of the stack),
whatever its opacity, like ordinary translucent meshes.

In the unified system ([picking_system.md](picking_system.md)) a CSG hit also carries `CsgPickDetail`, and a query
with `maxHits > 1` returns the visible surface of each base under the pixel.

How it works: the engine asks every registered renderer after recording the mesh picker and orders all hits. `CsgRenderer::pick` (`CsgPicker`)
rasterizes all operands of the visible bases, both faces and without a depth test, through the view projection
cropped to the pixel into a one-pixel fragment list (`csg_pick_collect`). A second 1x1 pass (`csg_pick_resolve`)
runs the surface logic of the resolve pass for that pixel (a copy of `csg_resolve.frag`: keep the two in sync) and
writes the nearest result surface (kind, base, tool, normal, view depth) to a storage buffer that is read back. The
world point is rebuilt on the CPU from the view depth in double precision (exact to float rounding of the depth, no
ray casting). Picks do not touch the frame's fragment storage and use pick-private buffers, so they work at any
time, also between frames and while the main storage is reallocated. The picker honours `fragmentsPerPixel` and
`maxLayers` of the scene settings (with the same overflow behaviour, but silently: pick results of an overflowing
pixel may be wrong exactly where the rendered pixel is).

Surface coordinates (CPU, no GPU work), in `<mvx/csg/CsgPicking.hpp>` / `<mvx/rendering/PickCoordinates.hpp>`:

```cpp
auto snapshot = engine.extract(scene);
auto hit = engine.pickPoint(snapshot, camera, options).value();
if (hit)
    if (auto c = csgSurfaceCoordinates(*hit, *snapshot, engine.meshLibrary())) {
        c->localPosition;      // hit point in the base mesh's local space
        c->triangle;           // nearest triangle of the base mesh, with c->barycentric and c->nearestVertex
        c->triangleDistance;   // 0 on the base surface, > 0 on a cut face (which is not part of the base mesh)
    }
```

`csgSurfaceCoordinates` handles CSG bases and falls back to `pickSurfaceCoordinates` (ordinary meshes of the
snapshot). Without mesh data (`meshes == nullptr`) only `localPosition` is filled. The triangle search is brute force,
O(triangles), meant for single picks.

## Limitations

* **Translucent CSG takes part in the unified transparency system** ([unified_transparency.md](unified_transparency.md)).
  Sorted: the result is one object ordered by mean depth against other translucent objects; WeightedBlended:
  weighted at the nearest surface; DepthPeeling: exact interleaving with ordinary translucent meshes (surfaces are
  filtered per depth slab). Resolve counters and overflow stats are updated on the last draw only. Stacks ending
  in an opaque surface stay in the opaque stage.
* **The resolved stack is one fragment for the ordinary depth test:** an ordinary mesh that lies between layers
  of a translucent stack is tested against the stack's nearest surface only (collection itself is per-fragment,
  so geometry hidden by ordinary opaque meshes does not contribute).
* View clip planes are not applied to CSG operands (they would break the parity), nor to CSG picks; layer masks are.
* CSG picks report the nearest result surface of each base only; surfaces behind it in a translucent stack of the
  same base cannot be picked, and the pick uses a 1-sample target, so on silhouettes it can differ from a multisampled image by a pixel.
* Silhouettes are not anti-aliased even with MSAA (one record per pixel and surface; depth/colour are per pixel).
* Needs a device with fragment stores and atomics and buffer readback (Vulkan: `fragmentStoresAndAtomics`); if
  pipeline creation fails an error is logged and operands are not drawn.
* The per-view limits are enforced scene-wide at extraction.
* A paint tool's interior surface uses alpha `min(base opacity, 0.5)`, so it is only visible through a translucent base.

## Tests

| Target | Covers |
|---|---|
| `csg_capacity_policy_tests` (CPU) | clamping, 256 MiB cap, result-surface cap |
| `gpu_csg_model_tests` (CPU) | operand validation, transforms and parent chains, forward references, tool/base/operand limits, hidden operands, diagnostics, extraction |
| `gpu_csg_render_tests` (Vulkan) | subtraction, paint, precedence, opacity, surface modes, overlap and occlusion, overflow, interactive updates without re-upload, resource release/restore, MSAA, picking (base, cut face, far wall, hole, invisible tools, layers, nearest vs ordinary meshes, MSAA) and surface coordinates |
| `gpu_csg_quick_tests` (Vulkan) | `CSGVisualizer`, `MeshView.csgRole`, `sceneError`, QML scene rendering without validation messages |

Run with `ctest -R csg`. The GPU tests skip without a Vulkan device (`MVX_REQUIRE_GPU=1` makes that a failure).
