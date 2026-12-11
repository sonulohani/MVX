# Native Vulkan interoperability

**Status:** designed, not implemented in the first iteration. The CMake option
`MVX_ENABLE_NATIVE_VULKAN_INTEROP` is reserved; the generic API never exposes
Vulkan handles.

```mermaid
flowchart LR
    Pass["Application pass / renderer"] -->|"capability check"| Gate{"vulkan::NativeAccess available?"}
    Gate -- no --> Err["ErrorCode::Unsupported"]
    Gate -- yes --> H["QRhiVulkanNativeHandles (physDev, dev, queue, inst)"]
    Gate -- yes --> CB["QRhiVulkanCommandBufferNativeHandles"]
    CB --> Rec["Record only between cb->beginExternal() / endExternal()"]
```

## What QRhi allows (header-verified in 6.12)

* `QRhi::nativeHandles()` → `QRhiVulkanNativeHandles` (`physDev`, `dev`,
  `gfxQueueFamilyIdx`, `gfxQueue`, `inst`).
* `QRhiCommandBuffer::nativeHandles()` → `QRhiVulkanCommandBufferNativeHandles`
  (`VkCommandBuffer`), valid only inside a pass or between
  `beginExternal()`/`endExternal()`.
* `QRhiRenderPassDescriptor::nativeHandles()` →
  `QRhiVulkanRenderPassNativeHandles`.
* Importing a foreign device (`QRhiVulkanNativeHandles` as `importDevice`) and
  adding device extensions through `QRhiVulkanInitParams::deviceExtensions`.
* `QRhiVulkanQueueSubmitParams` to attach wait/signal semaphores to the
  next submit.
* Wrapping an externally created `VkImage` via `QRhiTexture::createFrom`.

## Supported (planned) operations

1. Query device/physical-device features and enable extra device extensions at
   context creation (initialization-time only).
2. Record native commands inside `beginExternal()/endExternal()` on the
   current command buffer.
3. Import/export textures and buffers with `createFrom`.
4. Semaphore interop through `QRhiVulkanQueueSubmitParams`.

## Prohibited

* Submitting to the graphics queue outside QRhi's submission, or `vkQueueWaitIdle`.
* Changing the layout of an image QRhi tracks without telling QRhi (restore it
  or use `QRhiTexture::setNativeLayout`).
* Destroying QRhi-owned `Vk*` objects, or using handles after
  `releaseResources`.
* Using native handles from another thread than the render-owning one.

Everything is capability gated (`GraphicsCapabilities::nativeVulkan`), with an
explicit `Unsupported` error where unavailable (Intel/NVIDIA extension sets
differ; both were verified as Vulkan 1.4 devices on the dev machine).
