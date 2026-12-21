// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Loads a volume with the MVX::Imaging readers and prints what was found: size, spacing, placement in patient
// space, voxel type, value range, and a small ASCII preview of the middle axial slice. No GPU or window needed.
//
// Usage: mvx_example_volume_info <path> [--series <SeriesInstanceUID>] [--recursive] [--no-preview]
//   path   a .nrrd/.nhdr, .nii/.nii.gz file, or a directory holding a DICOM series
//   For a DICOM directory the series found are listed first. With several series, pass --series to pick one
//   (the largest is shown otherwise).

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

#include <mvx/imaging/NrrdIo.hpp>

#include "VolumeFile.hpp"

using namespace mvx;

namespace {

const char* typeName(VoxelType t)
{
    switch (t) {
    case VoxelType::UInt8: return "uint8";
    case VoxelType::Int16: return "int16";
    case VoxelType::UInt16: return "uint16";
    case VoxelType::Float32: return "float32";
    }
    return "?";
}

void printVec(const char* label, const Vec3& v, const char* unit = "")
{
    std::printf("  %-12s (%.4f, %.4f, %.4f)%s\n", label, v.x, v.y, v.z, unit);
}

/// Middle axial slice (constant k) as characters, windowed to the 1st..99th percentile-ish range.
void preview(const ImageVolume& v)
{
    const VolumeGeometry& g = v.geometry();
    const int k = g.dims[2] / 2;
    const int cols = std::min(g.dims[0], 64);
    // characters are about twice as tall as wide: sample rows at 2x the column step
    const double step = static_cast<double>(g.dims[0]) / cols;
    const int rows = std::max(1, static_cast<int>(g.dims[1] / (step * 2.0)));

    double lo = v.maxValue(), hi = v.minValue();
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            const double val = v.value(static_cast<int>(c * step), static_cast<int>(r * step * 2.0), k);
            lo = std::min(lo, val);
            hi = std::max(hi, val);
        }
    static const char ramp[] = " .:-=+*#%@";
    std::printf("\nMiddle slice (k = %d), %.6g .. %.6g\n", k, lo, hi);
    for (int r = 0; r < rows; ++r) {
        std::string line;
        for (int c = 0; c < cols; ++c) {
            const double val = v.value(static_cast<int>(c * step), static_cast<int>(r * step * 2.0), k);
            const double t = hi > lo ? (val - lo) / (hi - lo) : 0.0;
            line += ramp[std::min(9, static_cast<int>(t * 10.0))];
        }
        std::printf("  %s\n", line.c_str());
    }
}

} // namespace

int main(int argc, char** argv)
{
    std::string path, series;
    bool recursive = false, showPreview = true;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--series") && i + 1 < argc)
            series = argv[++i];
        else if (!std::strcmp(argv[i], "--recursive"))
            recursive = true;
        else if (!std::strcmp(argv[i], "--no-preview"))
            showPreview = false;
        else
            path = argv[i];
    }
    if (path.empty()) {
        std::fprintf(stderr, "usage: %s <volume.nrrd | volume.nii[.gz] | dicom-directory> [--series UID] [--recursive] "
                             "[--no-preview]\n", argv[0]);
        return 2;
    }

    std::shared_ptr<const ImageVolume> volume;
    std::string format;
#if MVX_EXAMPLE_HAS_DICOM
    std::error_code ec;
    if (std::filesystem::is_directory(examples::detail::utf8Path(path), ec)) {
        auto list = listDicomSeries(path, recursive);
        if (!list) {
            std::fprintf(stderr, "error: %s\n", list.error().message.c_str());
            return 1;
        }
        std::printf("%zu DICOM series in %s\n", list.value().size(), path.c_str());
        for (const DicomSeriesInfo& s : list.value())
            std::printf("  #%-4d %-3s %4d images %4d x %-4d %s\n         %s\n", s.seriesNumber, s.modality.c_str(),
                        s.imageCount, s.columns, s.rows, s.seriesDescription.c_str(), s.seriesInstanceUid.c_str());
        if (list.value().empty())
            return 1;

        if (series.empty()) {
            series = std::max_element(list.value().begin(), list.value().end(),
                                      [](const DicomSeriesInfo& a, const DicomSeriesInfo& b) {
                                          return a.imageCount < b.imageCount;
                                      })->seriesInstanceUid;
            if (list.value().size() > 1)
                std::printf("(showing the largest; pick another with --series)\n");
        }
        DicomLoadOptions options;
        options.seriesInstanceUid = series;
        options.recursive = recursive;
        auto loaded = loadDicomSeries(path, options);
        if (!loaded) {
            std::fprintf(stderr, "error: %s\n", loaded.error().message.c_str());
            return 1;
        }
        volume = loaded.value().volume;
        format = "DICOM";
    } else
#endif
    {
        auto loaded = examples::loadVolumeFile(path);
        if (!loaded) {
            std::fprintf(stderr, "error: %s\n", loaded.error().message.c_str());
            return 1;
        }
        volume = loaded.value().volume;
        format = loaded.value().format;
        if (!loaded.value().note.empty())
            std::printf("note: %s\n", loaded.value().note.c_str());
    }

    const VolumeGeometry& g = volume->geometry();
    std::printf("\n%s volume\n", format.c_str());
    std::printf("  dimensions   %d x %d x %d voxels (%.1f MiB as %s)\n", g.dims[0], g.dims[1], g.dims[2],
                static_cast<double>(volume->byteSize()) / (1024.0 * 1024.0), typeName(volume->type()));
    std::printf("  spacing      %.4g x %.4g x %.4g mm\n", g.spacing.x, g.spacing.y, g.spacing.z);
    const Vec3 ext = g.extentMm();
    std::printf("  extent       %.1f x %.1f x %.1f mm\n", ext.x, ext.y, ext.z);
    std::printf("  patient frame %s\n", g.frame == PatientFrame::LPS ? "LPS (DICOM)" : "RAS (NIfTI/Slicer)");
    printVec("origin", g.origin, " mm");
    printVec("i direction", g.direction[0]);
    printVec("j direction", g.direction[1]);
    printVec("k direction", g.direction[2]);
    printVec("centre", g.centerPatient(), " mm");
    std::printf("  values       %.6g .. %.6g", volume->minValue(), volume->maxValue());
    if (volume->rescaleSlope() != 1.0 || volume->rescaleIntercept() != 0.0)
        std::printf("  (value = stored * %.6g + %.6g)", volume->rescaleSlope(), volume->rescaleIntercept());
    std::printf("\n");

    if (showPreview)
        preview(*volume);
    return 0;
}
