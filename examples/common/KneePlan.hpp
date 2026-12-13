// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Demo data for the annotation examples (native and Qt Quick): anatomical landmarks derived from the extents of
// the knee bone models in examples/assets, a resection plane, a drill trajectory, simulated probe samples and a
// simulated registration error. Everything is approximate and only meant to give the visualization primitives
// something realistic to show; it is not a planning algorithm.

#include <string>
#include <vector>

#include <mvx/core/Math.hpp>
#include <mvx/geometry/TriangleMesh.hpp>

namespace mvx::examples {

struct KneeLandmarks {
    Vec3 femoralHead;         ///< centre of the femoral head
    Vec3 kneeCenter;          ///< middle of the distal femur (between the epicondyles)
    Vec3 medialEpicondyle, lateralEpicondyle;
    Vec3 distalFemur;         ///< distal-most point on the femoral mechanical axis
    Vec3 plateauCenter;       ///< centre of the tibial plateau
    Vec3 tibialEntry;         ///< entry point of a tibial trajectory (anterior of the plateau)
    Vec3 ankleCenter;
    Vec3 proximal;            ///< unit vector from the knee to the hip (femoral mechanical axis, proximal)
    bool right = true;
};

/// Landmarks of a femur and tibia (patient mm, LPS: +x left, +y posterior, +z superior).
[[nodiscard]] KneeLandmarks analyzeKnee(const TriangleMesh& femur, const TriangleMesh& tibia, bool rightSide);

/// A distal femoral cut perpendicular to the mechanical axis `depthMm` above the distal-most point, tilted by
/// `varusDegrees` (+ varus) about the antero-posterior axis.
struct ResectionPlane {
    Vec3 center, normal;
};
[[nodiscard]] ResectionPlane resectionPlane(const KneeLandmarks& k, double depthMm, double varusDegrees);

/// A drill path from the tibial entry point down the tibial shaft with two bends.
[[nodiscard]] std::vector<Vec3> tibialTrajectory(const KneeLandmarks& k);

/// `count` points on the distal femoral surface, as a tracked probe would digitize them (noise in mm).
[[nodiscard]] std::vector<Vec3> probeSamples(const TriangleMesh& femur, const KneeLandmarks& k, int count, unsigned seed,
                                             double noiseMm = 0.6);

/// The femur with a simulated registration error (small rotation, translation and a smooth ripple), to be
/// compared with the original by surfaceDistances().
[[nodiscard]] TriangleMesh registrationDemoSurface(const TriangleMesh& femur, const KneeLandmarks& k);

/// Mean of a set of numbers (0 for none).
[[nodiscard]] double mean(const std::vector<float>& v);

} // namespace mvx::examples
