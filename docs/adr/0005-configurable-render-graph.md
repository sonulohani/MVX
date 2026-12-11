# ADR-0005: Configurable render graph with typed resources

Status: accepted (2026-12-11)

## Context
Pipelines must be replaceable by applications; ordering should follow data dependencies.

## Requirements
Compute and graphics passes; cycle detection; validation; lifetime analysis; testable without GPU.

## Decision
RenderGraph holds IRenderPass objects; resources are typed ResourceIds created before passes; builder declares read/write; compile() sorts deterministically and validates; execution maps ids to QRhi resources.

## Alternatives
Hardcoded pass sequence; string-keyed blackboard; full frame-graph with aliasing.

## Tradeoffs
No aliasing or manual barriers since QRhi does not offer them.

## Consequences
Applications can replace the default pipeline; the compiled graph is cacheable and diagrammable.

## Known limitations
Aliasing deferred; resources in the first slice are textures only.
