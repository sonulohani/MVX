# ADR-0012: Dependency management

Status: accepted (2026-12-11)

## Context
MVX should not force a package manager or download behind consumers backs.

## Requirements
Minimal dependencies; optional ones stay optional.

## Decision
find_package first; FetchContent only when MVX_FETCH_DEPENDENCIES=ON (dev presets); installed package uses find_dependency. Required: Qt, EnTT. Eigen/DCMTK/ITK/VTK optional or deferred.

## Alternatives
Conan/vcpkg as mandatory; vendoring EnTT.

## Tradeoffs
Slightly more configure-time friction without a fetch option.

## Consequences
Consumers choose how to obtain EnTT.

## Known limitations
No lockfile yet.
