// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <mvx/detail/shaders_annotation.hpp>

namespace mvx {

inline void registerAnnotationShaders()
{
    detail::registerShaders_annotation();
}

} // namespace mvx
