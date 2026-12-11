# ADR-0010: Coordinate, unit and math conventions; own math kit

Status: accepted (2026-12-11)

## Context
Medical work needs unambiguous, testable conventions and double precision; Eigen is not installed.

## Requirements
mm, right-handed, column-vector, column-major, double on CPU, explicit float conversion.

## Decision
Core ships a small double-precision math kit (Vec3, Mat4, Quat, Transform) with the conventions in docs/medical_coordinates.md. Eigen is deferred behind the same API if heavy linear algebra is needed.

## Alternatives
Eigen now (new public dependency); QMatrix4x4 (float only); glm.

## Tradeoffs
More code to maintain; no dependency.

## Consequences
Deterministic CPU-only tests of all conventions.

## Known limitations
No decompositions beyond TRS; no SVD/solvers.
