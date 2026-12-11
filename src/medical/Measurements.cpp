// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/medical/Measurements.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace mvx {

double angleDegrees(const Vec3& a, const Vec3& vertex, const Vec3& b)
{
    const Vec3 u = a - vertex, v = b - vertex;
    const double lu = length(u), lv = length(v);
    if (lu == 0.0 || lv == 0.0)
        return 0.0;
    return degrees(std::acos(std::clamp(dot(u, v) / (lu * lv), -1.0, 1.0)));
}

double polylineLengthMm(std::span<const Vec3> points)
{
    double total = 0;
    for (std::size_t i = 1; i < points.size(); ++i)
        total += distanceMm(points[i - 1], points[i]);
    return total;
}

double polygonAreaMm2(std::span<const Vec3> v)
{
    if (v.size() < 3)
        return 0.0;
    // |sum of cross products of the fan from vertex 0| / 2 is the projected area on the fan normal.
    Vec3 sum;
    for (std::size_t i = 1; i + 1 < v.size(); ++i)
        sum = sum + cross(v[i] - v[0], v[i + 1] - v[0]);
    return 0.5 * length(sum);
}

Result<MeasurementPlane> planeFromPoints(const Vec3& a, const Vec3& b, const Vec3& c)
{
    const Vec3 n = cross(b - a, c - a);
    const double l = length(n);
    if (l < 1e-12)
        return makeError(ErrorCode::InvalidArgument, "the three points are collinear");
    return MeasurementPlane{a, n * (1.0 / l)};
}

Result<RoiStatistics> sphereStatistics(const ImageVolume& volume, const Vec3& centre, double radius)
{
    if (!(radius > 0.0))
        return makeError(ErrorCode::InvalidArgument, "radius must be positive");
    const VolumeGeometry& g = volume.geometry();
    // Bounding box in voxel space: the sphere's extent along each voxel axis is radius / spacing.
    const Vec3 c = g.patientToVoxel(centre);
    const int lo[3] = {static_cast<int>(std::floor(c.x - radius / g.spacing.x)),
                       static_cast<int>(std::floor(c.y - radius / g.spacing.y)),
                       static_cast<int>(std::floor(c.z - radius / g.spacing.z))};
    const int hi[3] = {static_cast<int>(std::ceil(c.x + radius / g.spacing.x)),
                       static_cast<int>(std::ceil(c.y + radius / g.spacing.y)),
                       static_cast<int>(std::ceil(c.z + radius / g.spacing.z))};
    RoiStatistics st;
    st.min = std::numeric_limits<double>::max();
    st.max = std::numeric_limits<double>::lowest();
    double sum = 0, sumSq = 0;
    for (int k = std::max(lo[2], 0); k <= std::min(hi[2], g.dims[2] - 1); ++k)
        for (int j = std::max(lo[1], 0); j <= std::min(hi[1], g.dims[1] - 1); ++j)
            for (int i = std::max(lo[0], 0); i <= std::min(hi[0], g.dims[0] - 1); ++i) {
                if (distanceMm(g.voxelToPatient({double(i), double(j), double(k)}), centre) > radius)
                    continue;
                const double v = volume.value(i, j, k);
                ++st.voxelCount;
                sum += v;
                sumSq += v * v;
                st.min = std::min(st.min, v);
                st.max = std::max(st.max, v);
            }
    if (st.voxelCount == 0)
        return makeError(ErrorCode::InvalidArgument, "the region contains no voxel centres");
    const double n = static_cast<double>(st.voxelCount);
    st.mean = sum / n;
    st.stddev = std::sqrt(std::max(0.0, sumSq / n - st.mean * st.mean));
    st.volumeMm3 = n * g.spacing.x * g.spacing.y * g.spacing.z;
    return st;
}

Result<std::vector<double>> intensityProfile(const ImageVolume& volume, const Vec3& a, const Vec3& b, int samples)
{
    if (samples < 2)
        return makeError(ErrorCode::InvalidArgument, "a profile needs at least two samples");
    std::vector<double> out(static_cast<std::size_t>(samples));
    for (int i = 0; i < samples; ++i) {
        const double t = static_cast<double>(i) / (samples - 1);
        const auto v = volume.sample(a + (b - a) * t);
        out[static_cast<std::size_t>(i)] = v ? *v : std::numeric_limits<double>::quiet_NaN();
    }
    return out;
}

double thresholdVolumeMm3(const ImageVolume& volume, double low, double high)
{
    const VolumeGeometry& g = volume.geometry();
    std::uint64_t count = 0;
    for (int k = 0; k < g.dims[2]; ++k)
        for (int j = 0; j < g.dims[1]; ++j)
            for (int i = 0; i < g.dims[0]; ++i) {
                const double v = volume.value(i, j, k);
                if (v >= low && v <= high)
                    ++count;
            }
    return static_cast<double>(count) * g.spacing.x * g.spacing.y * g.spacing.z;
}

std::vector<Landmark> convertLandmarks(std::span<const Landmark> landmarks, PatientFrame target)
{
    std::vector<Landmark> out;
    out.reserve(landmarks.size());
    for (const Landmark& l : landmarks)
        out.push_back({l.name, convert(l.position, l.frame, target), target});
    return out;
}

Result<std::array<int, 3>> landmarkVoxel(const ImageVolume& volume, const Landmark& landmark)
{
    const VolumeGeometry& g = volume.geometry();
    const Vec3 p = g.patientToVoxel(convert(landmark.position, landmark.frame, g.frame));
    if (!g.containsIndex(p))
        return makeError(ErrorCode::InvalidArgument, "the landmark lies outside the volume");
    auto idx = [](double v, int n) { return std::clamp(static_cast<int>(std::lround(v)), 0, n - 1); };
    return std::array<int, 3>{idx(p.x, g.dims[0]), idx(p.y, g.dims[1]), idx(p.z, g.dims[2])};
}

} // namespace mvx
