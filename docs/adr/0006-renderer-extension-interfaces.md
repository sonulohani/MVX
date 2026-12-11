# ADR-0006: Renderer and pass extension interfaces

Status: accepted (2026-12-11)

## Context
Applications must add renderers and passes without modifying MVX; built-ins must not use private paths.

## Requirements
Small interface; explicit selection; DI; no ambiguity.

## Decision
IRenderer (render pure, others defaulted) and IRenderPass; registration by typed factory, instance or callable in EngineBuilder; selection by data kind plus RendererOverrideComponent; MeshRenderer and OpaquePass use only public APIs.

## Alternatives
Central switch; renderer-entity matching by predicates (ambiguity); inheritance trees.

## Tradeoffs
Data-kind selection is simple but cannot express arbitrary predicates.

## Consequences
Custom extraction + renderer + pass is demonstrated from a consumer test.

## Known limitations
Predicate based selection can be added later.
