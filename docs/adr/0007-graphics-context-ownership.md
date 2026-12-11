# ADR-0007: Owned vs. borrowed graphics context

Status: accepted (2026-12-11)

## Context
Standalone apps need MVX to create the device; Qt Quick needs MVX to use the host QRhi.

## Requirements
Never destroy borrowed objects; explicit ownership vocabulary.

## Decision
GraphicsContext::createOwned and ::borrow. Owned contexts own QVulkanInstance and QRhi. Borrowed contexts never delete or begin host frames. FrameMode makes the frame owner explicit.

## Alternatives
One implicit mode (breaks Qt Quick); duplicating QRhi (two devices).

## Tradeoffs
Callers must respect thread affinity of the borrowed QRhi.

## Consequences
Both models are testable; the borrowed one is covered by an integration test.

## Known limitations
Host-managed frames are designed, not implemented.
