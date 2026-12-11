# ADR-0009: Qt Quick through QQuickRhiItem

Status: accepted (2026-12-11)

## Context
Qt Quick integration must be optional and honor GUI/render thread separation.

## Requirements
No GPU objects in QML; borrowed context; snapshot hand-off in synchronize().

## Decision
MVX::QtQuick (planned) uses QQuickRhiItem; QSGRenderNode reserved as a later optimization.

## Alternatives
QSGRenderNode first (cannot own targets or multi-pass); QWindow-based rendering.

## Tradeoffs
One extra composition step.

## Consequences
Core engine stays Qt Quick free.

## Known limitations
Not implemented yet.
