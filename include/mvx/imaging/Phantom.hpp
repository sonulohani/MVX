// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>

#include <mvx/imaging/Export.hpp>
#include <mvx/imaging/ImageVolume.hpp>

namespace mvx {

/// Synthetic CT-like volumes (Int16, Hounsfield units) for tests, examples and demos.
/// Geometry is centred on the patient origin.
///
/// `makeCtPhantom`: air (-1000) around an ellipsoidal soft-tissue body (40 HU)
/// containing a bone sphere (1000 HU) off-centre towards +x and a lung-like cavity
/// (-700 HU) towards -x. `size` is the number of voxels per axis.
[[nodiscard]] MVX_IMAGING_EXPORT Result<std::shared_ptr<const ImageVolume>>
makeCtPhantom(int size = 64, double spacingMm = 2.0);

/// A single sphere of `inside` in `outside`, radius in mm, centred in the volume.
[[nodiscard]] MVX_IMAGING_EXPORT Result<std::shared_ptr<const ImageVolume>>
makeSpherePhantom(std::array<int, 3> dims, Vec3 spacingMm, double radiusMm, std::int16_t inside,
                  std::int16_t outside);

} // namespace mvx
