// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <mvx/core/Math.hpp>

namespace mvx {

/// Anatomical convention of a patient/image frame (see docs/medical_coordinates.md).
enum class PatientFrame {
    LPS,  ///< DICOM: +x Left, +y Posterior, +z Superior
    RAS,  ///< NIfTI / Slicer: +x Right, +y Anterior, +z Superior
};

/// LPS <-> RAS flips x and y (a 180 degree turn about Z, handedness preserved).
[[nodiscard]] constexpr Vec3 convert(const Vec3& p, PatientFrame from, PatientFrame to) noexcept
{
    return from == to ? p : Vec3{-p.x, -p.y, p.z};
}

/// The same conversion as a matrix (apply to column vectors).
[[nodiscard]] inline Mat4 frameConversion(PatientFrame from, PatientFrame to) noexcept
{
    Mat4 m;
    if (from != to) {
        m.at(0, 0) = -1;
        m.at(1, 1) = -1;
    }
    return m;
}

} // namespace mvx
