// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstddef>
#include <memory>
#include <span>
#include <string>

#include <mvx/core/Result.hpp>
#include <mvx/imaging/Export.hpp>
#include <mvx/imaging/ImageVolume.hpp>

namespace mvx {

/// Reads a 3D scalar volume from a NIfTI-1 or NIfTI-2 single file (`.nii`, or gzip-compressed `.nii.gz`;
/// compression is detected from the content, not the extension).
///
/// Supported: both byte orders; datatypes uint8, int8, int16, uint16, int32, uint32, int64, uint64, float32
/// and float64; `scl_slope` / `scl_inter` (carried as the volume's rescale slope and intercept); spatial units
/// metre, millimetre and micron (converted to millimetres).
///
/// Geometry: the sform affine when `sform_code > 0`, else the qform quaternion when `qform_code > 0`, else the
/// plain `pixdim` scaling. The world space is NIfTI's RAS+, so volumes have `PatientFrame::RAS`. The affine's
/// columns are split into direction cosines and spacing; they must be orthogonal (no shear). Files stored
/// left-handed (the usual "radiological" storage order, a negative determinant) are flipped along the first axis
/// so that the direction cosines are right-handed, which keeps every voxel at the same patient position.
///
/// Data with more than three dimensions (time series) loads the first 3D volume. Fewer than three dimensions
/// load as a single slice.
///
/// Voxel type: uint8, int16, uint16 and float32 files keep their type. Anything else (int8, int32, uint32, int64,
/// uint64, float64) is converted to the smallest type that holds every value losslessly: int16 or uint16 when
/// all values are integers in range, otherwise float32.
/// Not supported: `.hdr` / `.img` pairs, complex and RGB datatypes, NIfTI-2 files larger than 2^32 voxels.
[[nodiscard]] MVX_IMAGING_EXPORT Result<std::shared_ptr<const ImageVolume>> loadNifti(const std::string& utf8Path);

/// Same as `loadNifti` for a complete file held in memory (plain or gzip-compressed).
[[nodiscard]] MVX_IMAGING_EXPORT Result<std::shared_ptr<const ImageVolume>>
readNifti(std::span<const std::byte> file);

} // namespace mvx
