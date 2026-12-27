// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <mvx/detail/shaders_volume.hpp>
#include <mvx/detail/shaders_volume_oit.hpp>
#include <mvx/detail/shaders_streamed_volume_oit.hpp>
#include <mvx/detail/shaders_volume_abuffer.hpp>
#include <mvx/detail/shaders_streamed_volume_abuffer.hpp>
#include <mvx/detail/shaders_volume_pick_streamed.hpp>

namespace mvx {

inline void registerVolumeShaders()
{
    detail::registerShaders_volume();
    detail::registerShaders_volume_oit();
    detail::registerShaders_streamed_volume_oit();
    detail::registerShaders_volume_abuffer();
    detail::registerShaders_streamed_volume_abuffer();
    detail::registerShaders_volume_pick_streamed();
}

} // namespace mvx
