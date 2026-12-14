// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <mvx/detail/shaders_rendering.hpp>
#include <mvx/detail/shaders_rendering_oit.hpp>
#include <mvx/detail/shaders_rendering_peel.hpp>
#include <mvx/detail/shaders_rendering_abuffer.hpp>

namespace mvx {

/// Makes the built-in mesh shaders known to loadShader() (idempotent).
inline void registerRenderingShaders()
{
    detail::registerShaders_rendering();
    detail::registerShaders_rendering_oit();
    detail::registerShaders_rendering_peel();
    detail::registerShaders_rendering_abuffer();
}

} // namespace mvx
