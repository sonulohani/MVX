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

/// Reads a 3D scalar volume from a NRRD file (`.nrrd`, or a `.nhdr` header with a detached data file).
///
/// Supported: NRRD0001..0005 headers; `dimension: 3`; `encoding` raw, gzip (`gz`) and ascii (`text`, `txt`);
/// `endian` little and big; `byte skip` / `line skip`; types int8/uint8/int16/uint16/int32/uint32/int64/uint64/
/// float/double; `space` left-posterior-superior (LPS) or right-anterior-superior (RAS) with `space directions`
/// and `space origin` (without them: `spacings` or unit spacing, LPS); a single `data file`.
/// Not supported: bzip2 / hex encodings, `data file` lists, more or fewer than three dimensions.
///
/// Voxel type: uint8, int16, uint16 and float32 files keep their type. Anything else (int8, int32, int64,
/// double, ascii) is converted to the smallest type that holds it losslessly: int16 or uint16 when every value
/// is an integer in range (this is the usual CT case: Hounsfield units written as `double`), otherwise float32.
/// The geometry comes from the header; direction vectors are split into direction cosines and spacing, so they
/// must be orthogonal and right-handed.
[[nodiscard]] MVX_IMAGING_EXPORT Result<std::shared_ptr<const ImageVolume>> loadNrrd(const std::string& utf8Path);

/// Same as `loadNrrd` for a complete NRRD file held in memory. `baseDirectory` (UTF-8) resolves a relative
/// `data file`; leave it empty to reject detached data.
[[nodiscard]] MVX_IMAGING_EXPORT Result<std::shared_ptr<const ImageVolume>>
readNrrd(std::span<const std::byte> file, const std::string& baseDirectory = {});

} // namespace mvx
