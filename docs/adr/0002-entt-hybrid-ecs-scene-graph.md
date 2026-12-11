# ADR-0002: EnTT with a hybrid ECS + scene graph

Status: accepted (2026-12-11)

## Context
The scene needs extensible data (application components) and spatial hierarchy with a single identity per object.

## Requirements
One identity; arbitrary application components; typed queries; hierarchy invariants cannot be broken through public API; no custom ECS.

## Decision
EnTT stores components. Hierarchy is an intrusive parent/firstChild/prev/next component that is read-only to callers. mvx::Entity wraps the EnTT id plus a scene tag. Scene exposes controlled mutation (add/patch/replace/remove) that also records changes.

## Alternatives
Separate node objects (duplicate identity); vector-of-children (allocation per node); custom ECS (cost, risk); flecs (C dependency).

## Tradeoffs
EnTT is header-only and fast; its headers become a compile-time dependency of Scene.hpp.

## Consequences
Cheap component add/remove, cache-friendly queries, trivial hierarchy copying.

## Known limitations
Consumers and MVX must use compatible EnTT versions; reserved components cannot be modified by callers.
