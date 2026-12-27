# Resource management and graphics-context ownership

## Context ownership

```mermaid
flowchart TD
    subgraph A["Model A: MVX-owned"]
      A1[QVulkanInstance] --> A2[QRhi] --> A3[MVX frames, targets, resources]
    end
    subgraph B["Model B: borrowed"]
      B1["Host QRhi (Qt Quick, other app)"] -. not owned .-> B2[GraphicsContext view]
      B2 --> B3["MVX resources (owned by MVX)"]
    end
```

| Term | Meaning | Examples |
|---|---|---|
| Owned | created and destroyed by MVX | `GpuMeshCache` buffers, transient textures, an owned `QRhi` |
| Borrowed | exists in the host; MVX uses it and must not destroy it | host `QRhi`, host command buffer |
| Imported | host-created resource used as a render-graph input | the view colour texture handed to `render()` |
| Shared | one resource used by several views/engines | meshes and volume textures in the device-wide caches (`SharedGpuResources`), see below |

`GraphicsContext::createOwned(config, logger)` builds Model A.
`GraphicsContext::borrow(QRhi*)` builds Model B: the destructor never deletes the
`QRhi`/instance, `ownsDevice()` is false, and MVX never calls
`beginFrame`/`endFrame` unless the caller selects `EngineOffscreen` while the
host has no frame in flight. An owned context destroys its resources *before*
the `QRhi`; destruction order is enforced in the destructor.

## Handles

`Handle<Tag>` = `{uint32 index, uint32 generation}` (+ store id for ownership
validation in `MeshLibrary`). Typed aliases: `MeshHandle`, `VolumeHandle`,
`MaterialHandle`, `TextureHandle`, ... A *CPU asset handle* (`MeshHandle`) is
distinct from GPU state: the GPU copy lives in `GpuMeshCache`, keyed by
handle, and is rebuilt when the provider's revision changes. One asset may be
resident on several devices/engines, or not at all.

## Lifecycle of a GPU mesh

```mermaid
stateDiagram-v2
    [*] --> Absent
    Absent --> Resident: prepare() sees handle, uploads (batched)
    Resident --> Resident: revision unchanged, no work
    Resident --> Stale: provider revision changed
    Stale --> Resident: re-upload (old buffers deleteLater)
    Resident --> Retired: handle destroyed / engine shutdown
    Retired --> [*]: buffers deleteLater (after in-flight frames)
```

## Rules

* No per-frame uploads of unchanged data (revision compare).
* Destruction goes through `QRhiResource::deleteLater()`, which QRhi defers
  until in-flight frames have completed.
* Device loss / context invalidation: the engine calls `releaseResources()` on
  caches and renderers, discards graph-owned transients, and re-initializes on
  the new device. CPU assets are untouched.
* Retirement is thread-safe: `Resource` creation/deletion and the per-frame-slot retire lists are mutex protected, so
  resources may be deleted from any thread (destroy callbacks run unlocked, on the thread that advances the frame).
  `retire()` before the first frame or after teardown frees immediately (nothing can be in flight).
* Leak diagnostics: `rhi::Device::resourceStats()` reports live resources, retired objects still waiting for their
  frames and pending readbacks. A device destroyed while resources are still alive releases them (they become
  harmless orphans) and reports the count and first names through the message callback (severity 3).
  Name resources with `setName()` to make that report useful.
* Dependent objects never dangle: the device tracks which objects hold raw pointers to which (a
  `ShaderResourceBindings` to its buffers/textures/samplers, a pipeline to its SRB). Deleting or recreating a
  referenced buffer/texture/sampler *invalidates* the SRB (`isValid()` is false, its descriptor set is dropped, binding
  it is skipped with a warning, `create()` rebuilds it); deleting an SRB clears the pointer in the pipelines built on it;
  deleting the pipeline/SRB being recorded makes the command buffer forget it. A failed `create()` leaves no
  half-written descriptor set. A `TextureRenderTarget` tracks its attachment textures and render pass the same way:
  deleting or recreating one releases the framebuffer (passes against the target are skipped until `create()`
  succeeds again) and a deletion also clears the target's own pointers. Pipelines and render targets track their
  SRB / render pass from the moment `setShaderResourceBindings()` / `setRenderPassDescriptor()` is called (not only
  from `create()`), so deleting one before `create()` makes `create()` fail instead of dereferencing it. Deleting
  resources that are referenced this way must be serialised with recording on the same device.
* Budget: `ResourceConfig::gpuMemoryBudget` is compared with the tracked bytes (sum of buffer/texture sizes
  created by MVX, per device; the engine passes it to `SharedGpuResources::setBudget`). Before an upload that would
  exceed it, `GpuMeshCache` evicts least-recently-used meshes that the current frame has not handed out (an evicted
  mesh uploads again when it is next drawn; `budgetEvictionCount()`). Resources that cannot be evicted - meshes in
  use this frame, volume textures held by renderers, render targets - may still exceed it: the upload goes ahead,
  `overBudgetUploadCount()` / `SharedGpuResources::overBudgetBytes()` report it and one warning is logged. Volume
  textures are not evicted (their `shared_ptr`s are held by the views that draw them); streamed volumes already
  keep their own brick budget.

## Async mesh preparation and upload throttling

Both are opt-in through `ResourceConfig` and affect meshes only (`GpuMeshCache::setUploadPolicy`).

* `asyncMeshPreparation`: the interleaved vertex data (and generated normals) of a new or updated mesh is built on a
  worker thread. Until it is ready `acquire()` returns nothing for a new mesh and keeps returning the previous
  revision for an updated one; `GpuMeshCache::pendingCount()` is non-zero and the engine sets
  `FrameStats::redrawRequested` so the host asks for another frame. The GPU upload itself still happens inside the
  frame on the render thread: the Vulkan device is single-threaded, and a separate transfer queue is not used.
* `meshUploadBytesPerFrame`: caps the bytes of new meshes uploaded per frame (at least one mesh always goes, so a
  large mesh cannot starve). The rest wait for later frames (`throttledCount()`), which turns a hitch when a big
  scene is loaded into a few slightly longer frames.

Measured on the six example bone meshes (`mvx_bench mesh --async-meshes`): preparing a mesh takes about 0.2 ms, so
the scene is complete at about the same time (7-12 ms, dominated by creating the pipelines); the first frame returns
after ~1 ms instead of 8-10 ms. The option pays off for large meshes, where `mesh.prepare` is the larger part; it
does nothing for volumes, whose upload is a single texture (see the staging pool and the move upload).

## Staging pool

Uploads (static buffers, textures) go through a host-visible staging buffer per update batch. The device keeps
returned staging buffers in a pool (capped at 128 MiB; buffers over 64 MiB, such as a whole volume, are freed after
use) and hands them out again once the frame slot that used them has completed, instead of allocating and freeing
device memory in every frame that uploads. Measured with `mvx_bench upload` (4 MiB per frame): the allocation cost
drops from about 0.25 ms to 0.005 ms per frame and the worst frames (8-11 ms stalls) disappear; the mean frame time
is unchanged because the copy itself dominates. Profiler zones: `gpu.stagingAlloc`, `gpu.stagingFill`.

## Pipeline cache

Every device has one `VkPipelineCache`, shared by all pipelines created on it. Set
`GraphicsConfig::pipelineCachePath` (owned devices) to keep it between runs: the file is read when the device is
created and written (to a temporary file, then renamed) when the device is destroyed or on
`rhi::Device::savePipelineCache()`. A file that is missing, truncated, or written by another GPU or driver (the
Vulkan cache header - vendor, device, `pipelineCacheUUID` - is checked before the driver sees it) is ignored and
replaced. The gain depends on the driver's shader compiler: on the development machine the first mesh frame goes
from about 11 ms to 9 ms, a larger win is expected on drivers that compile slowly. Adopted devices are not
persisted; the host owns the device.

## Sharing GPU resources across views (ADR-0014)

Everything that belongs to a Vulkan device rather than to a view lives in a reference-counted
`SharedGpuResources`: the `rhi::Device` wrapper, `trackedGpuBytes()` (counted once), and device-wide caches
(`GpuMeshCache` per mesh provider, the volume texture cache). A `GraphicsContext` is one *view* of it.

| Scenario | How the views get one device |
|---|---|
| One engine | nothing changes; the engine's context owns its own `SharedGpuResources` |
| Several engines, MVX-owned device | `builder.shareResourcesWith(otherEngine)` or `builder.useSharedResources(engine.sharedResources())` (also inherits the mesh provider) |
| Several engines over a host's `VkDevice` (Qt Quick, ImGui, ...) | automatic: `useExternalContext` / `GraphicsContext::adopt` reuse the `rhi::Device` of the live context over the same `VkDevice` |

* Shared: mesh vertex/index buffers (keyed by handle and revision), volume 3D textures (keyed by provider, handle,
  downsample limits and revision), the device's pipeline cache and descriptor/pipeline layouts.
* Per view: render targets, OIT/peel/CSG storage, uniform ring buffers, descriptor sets, pipelines, picking, the
  transfer-function LUTs and the bricked streaming atlases (camera dependent).
* Lifetime: caches are held by their users (engines, renderers); the last one to let go frees the GPU memory through the
  retire lists, and the device (owned: destroyed; adopted: detached) goes with the last context or cache.
  `Engine::releaseGpuResources()` clears the shared mesh cache for everybody; other views upload lazily again.
* Upload ordering: the view that needs a resource first records the upload into its frame; the entry is stamped
  with `rhi::Device::recordingStamp()` and other views use it once `isAvailable(stamp)` (see ADR-0014).
* Threads: caches are mutex protected; the device is single-threaded, so views sharing it render one after the other.

## Picking

Pick targets and uniform buffers belong to the view (engine and renderers); readback buffers are pooled per device
(at most 32 MiB kept) and retired with their frame. See [picking_system.md](picking_system.md#resources).
