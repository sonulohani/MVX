# ADR-0003: Public API isolation of third-party types

Status: accepted (2026-12-11)

## Context
Generic APIs must not expose entt::registry, entt::entity, QRhi or Vulkan.

## Requirements
Stable generic API; no hidden coupling; zero-cost typed access.

## Decision
Generic signatures use only MVX types (Entity, handles, Result, math). Template bodies may include EnTT headers inside mvx::detail. QRhi/Vulkan appear only in Graphics/Rendering interfaces whose purpose is GPU access, and in a future mvx::vulkan namespace.

## Alternatives
Pimpl everything (breaks templates/typed queries, adds indirection); expose EnTT (locks the API).

## Tradeoffs
Header dependency remains for Scene; the API itself can be re-implemented over another store.

## Consequences
Consumers write EnTT-free code; swapping the storage engine is source-compatible for them.

## Known limitations
ABI is not stable across EnTT versions; tracked by CI when it exists.
