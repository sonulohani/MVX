// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include <mvx/core/Math.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/imaging/ImageVolume.hpp>
#include <mvx/medical/Export.hpp>

namespace mvx {

// ---- geometric measurements (patient or world mm, any consistent frame) ----

[[nodiscard]] inline double distanceMm(const Vec3& a, const Vec3& b) { return length(b - a); }

/// Angle at `vertex` between the rays to `a` and `b`, in degrees (0..180). A zero-length arm gives 0.
[[nodiscard]] MVX_MEDICAL_EXPORT double angleDegrees(const Vec3& a, const Vec3& vertex, const Vec3& b);

/// Sum of segment lengths.
[[nodiscard]] MVX_MEDICAL_EXPORT double polylineLengthMm(std::span<const Vec3> points);

/// Area of a planar polygon given by its vertices in order (any orientation); points
/// that are not coplanar are projected on the best-fit normal of the vertex fan.
[[nodiscard]] MVX_MEDICAL_EXPORT double polygonAreaMm2(std::span<const Vec3> vertices);

struct MeasurementPlane {
    Vec3 point;
    Vec3 normal{0, 0, 1}; ///< unit length
    [[nodiscard]] double signedDistance(const Vec3& p) const { return dot(normal, p - point); }
};
/// Plane through three points; fails for collinear points.
[[nodiscard]] MVX_MEDICAL_EXPORT Result<MeasurementPlane> planeFromPoints(const Vec3& a, const Vec3& b, const Vec3& c);

// ---- measurements in image data ----

struct RoiStatistics {
    std::size_t voxelCount = 0;
    double mean = 0, stddev = 0, min = 0, max = 0;  ///< physical values (e.g. HU)
    double volumeMm3 = 0;                           ///< voxelCount * voxel volume
};

/// Statistics of the voxels whose centres lie within `radiusMm` of `centre` (patient mm).
/// Fails when the sphere contains no voxel centre.
[[nodiscard]] MVX_MEDICAL_EXPORT Result<RoiStatistics> sphereStatistics(const ImageVolume& volume, const Vec3& centre,
                                                                        double radiusMm);

/// `samples` (>= 2) trilinear values along a to b, inclusive; positions outside the volume yield NaN.
[[nodiscard]] MVX_MEDICAL_EXPORT Result<std::vector<double>> intensityProfile(const ImageVolume& volume, const Vec3& a,
                                                                              const Vec3& b, int samples);

/// Volume of all voxels with physical value in [low, high], in mm^3 (e.g. segmenting bone by HU).
[[nodiscard]] MVX_MEDICAL_EXPORT double thresholdVolumeMm3(const ImageVolume& volume, double low, double high);

// ---- landmarks ----

struct Landmark {
    std::string name;
    Vec3 position;                          ///< mm
    PatientFrame frame = PatientFrame::LPS;
};

/// The same landmarks expressed in `target` (positions flip x/y between LPS and RAS).
[[nodiscard]] MVX_MEDICAL_EXPORT std::vector<Landmark> convertLandmarks(std::span<const Landmark> landmarks,
                                                                        PatientFrame target);

/// Voxel index nearest to a landmark, or an error when it lies outside the volume.
[[nodiscard]] MVX_MEDICAL_EXPORT Result<std::array<int, 3>> landmarkVoxel(const ImageVolume& volume,
                                                                          const Landmark& landmark);

} // namespace mvx
