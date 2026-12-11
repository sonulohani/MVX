# ADR-0011: Threading and synchronization

Status: accepted (2026-12-11)

## Context
MVX may run single-threaded, on an external render thread or in Qt Quick threaded rendering.

## Requirements
No locks on the render hot path; defined thread affinity.

## Decision
Scene is single-writer; render objects are bound to the render-owning thread; hand-off via immutable snapshots in an atomic mailbox. MVX creates no threads in this iteration.

## Alternatives
MVX-owned render thread (conflicts with Qt Quick); locking registry.

## Tradeoffs
Callers must sequence commit/extract with the host sync point.

## Consequences
Deterministic and race-free by construction.

## Known limitations
No async asset loading helpers yet.
