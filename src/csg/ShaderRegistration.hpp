// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <mvx/detail/shaders_csg.hpp>
#include <mvx/detail/shaders_csg_oit.hpp>
#include <mvx/detail/shaders_csg_abuffer.hpp>

namespace mvx {

inline void registerCsgShaders()
{
    detail::registerShaders_csg();
    detail::registerShaders_csg_oit();
    detail::registerShaders_csg_abuffer();
}

} // namespace mvx
