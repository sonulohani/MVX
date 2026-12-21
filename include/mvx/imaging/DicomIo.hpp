// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>
#include <span>
#include <string>
#include <vector>

#include <mvx/core/Result.hpp>
#include <mvx/imaging/Export.hpp>
#include <mvx/imaging/ImageVolume.hpp>

namespace mvx {

/// What identifies a DICOM series; all strings are as stored in the files.
struct DicomSeriesInfo {
    std::string seriesInstanceUid;
    std::string studyInstanceUid;
    std::string modality;          ///< "CT", "MR", ...
    std::string seriesDescription;
    int seriesNumber = 0;          ///< 0 when absent
    int imageCount = 0;            ///< number of image files in the series
    int rows = 0;
    int columns = 0;
};

struct DicomLoadOptions {
    /// Series to load. Empty selects the only series found; when there are several, loading fails and
    /// `listDicomSeries` tells them apart.
    std::string seriesInstanceUid;
    /// Also look into sub-directories (directory overloads only).
    bool recursive = false;
};

struct DicomSeries {
    std::shared_ptr<const ImageVolume> volume;
    DicomSeriesInfo info;
};

/// The image series found in a directory. Files that are not DICOM images (a DICOMDIR, reports, other
/// files) are ignored whatever their extension. Sorted by series number, then UID.
[[nodiscard]] MVX_IMAGING_EXPORT Result<std::vector<DicomSeriesInfo>>
listDicomSeries(const std::string& utf8Directory, bool recursive = false);

/// Assembles one series of single-frame images into a 3D volume.
///
/// Supported: uncompressed transfer syntaxes (implicit VR little endian, explicit VR little and big endian);
/// one sample per pixel, MONOCHROME2; 8 and 16 bits allocated, signed or unsigned, with fewer bits stored;
/// `RescaleSlope` / `RescaleIntercept` (carried as the volume's rescale, so CT keeps its Hounsfield mapping;
/// when they differ between slices the volume is converted to float32 physical values).
///
/// Slices are ordered by their position along the slice normal (from `ImageOrientationPatient` and
/// `ImagePositionPatient`), not by file name or instance number. The volume is in `PatientFrame::LPS` with
/// the first slice at the origin. The grid must be regular: the slice spacing has to be uniform (within 1%),
/// every slice must have the same size, orientation and pixel spacing, and no two slices may share a
/// position. Gantry-tilted acquisitions, multi-frame (enhanced) objects and compressed images (JPEG, JPEG
/// 2000, RLE, deflate) are rejected with an explanatory error instead of being loaded wrongly.
[[nodiscard]] MVX_IMAGING_EXPORT Result<DicomSeries>
loadDicomSeries(const std::string& utf8Directory, const DicomLoadOptions& options = {});

/// Same for an explicit list of files (UTF-8 paths).
[[nodiscard]] MVX_IMAGING_EXPORT Result<DicomSeries>
loadDicomFiles(std::span<const std::string> utf8Paths, const DicomLoadOptions& options = {});

} // namespace mvx
