// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <array>
#include <memory>

#include <mvx/core/Result.hpp>
#include <mvx/imaging/ImageVolume.hpp>
#include <mvx/segmentation/Export.hpp>
#include <mvx/segmentation/LabelTable.hpp>
#include <mvx/segmentation/LabelVolume.hpp>

namespace mvx {

/// A synthetic abdominal CT and a label map of its structures, for tests, examples and benchmarks.
struct SegmentedPhantom {
    std::shared_ptr<const ImageVolume> ct;     ///< Int16, Hounsfield units, LPS, centred on the patient origin
    std::shared_ptr<const LabelVolume> labels; ///< the same anatomy on its own grid
    LabelTable table;
};

struct SegmentedPhantomOptions {
    int ctSize = 96;                 ///< voxels per axis
    double ctSpacingMm = 2.0;
    int labelSize = 96;              ///< voxels per axis; the box always matches the CT's
    LabelType labelType = LabelType::UInt32;
    /// Rotation of the label grid about the patient z axis, in radians: the map is then not axis aligned with the CT.
    double labelRotation = 0.0;
};

/// Ids of the phantom's structures. `Lesion` does not fit 16 bits: with a narrower labelType it is stored as
/// `LesionNarrow`.
namespace phantomLabels {
inline constexpr std::uint32_t Liver = 1, Spleen = 2, LeftKidney = 3, RightKidney = 4, Vertebra = 5;
inline constexpr std::uint32_t Lesion = 70000, LesionNarrow = 6; ///< a small sphere inside the liver
} // namespace phantomLabels

[[nodiscard]] MVX_SEGMENTATION_EXPORT Result<SegmentedPhantom>
makeSegmentedPhantom(const SegmentedPhantomOptions& options = {});

} // namespace mvx
