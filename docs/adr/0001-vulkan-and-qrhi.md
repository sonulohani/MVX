# ADR-0001: Vulkan as initial backend through QRhi

Status: superseded by ADR-0013 (2026-12-12)

## Context
MVX needs GPU-first rendering that also integrates with Qt Quick. Qt 6.12 ships QRhi with a Vulkan backend; two Vulkan 1.4 devices are present on the reference machine.

## Requirements
Vulkan first; Qt Quick interop; compute support; avoid writing a full abstraction over every graphics call.

## Decision
Use QRhi as the graphics abstraction with Vulkan as the only backend enabled and tested initially. MVX adds a thin layer (context ownership, capabilities, RAII resources, shader loading), not a second RHI. QRhi types are visible only in Graphics/Rendering public headers.

## Alternatives
Raw Vulkan (maximum control, no Qt Quick interop, large effort); bgfx/wgpu (new dependency, no QRhi interop); QRhi with all backends (untestable matrix).

## Tradeoffs
Lose some Vulkan features (aliasing, explicit barriers, bindless); gain Qt Quick integration, resource tracking, portability later. QRhi is a private-API surface with no compatibility promise.

## Consequences
Pin and document supported Qt minors; isolate version-sensitive calls in src/graphics. Native Vulkan extensions are a separate opt-in layer.

## Known limitations
See docs/qrhi_capabilities.md. Only Qt 6.12.0 verified.
