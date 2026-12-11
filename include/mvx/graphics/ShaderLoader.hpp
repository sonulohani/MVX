// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <rhi/qshader.h>

#include <QString>

#include <mvx/core/Result.hpp>
#include <mvx/graphics/Export.hpp>

namespace mvx {

/// Loads a pre-compiled .qsb (from the file system or a Qt resource path such
/// as ":/mvx/shaders/mesh.vert.qsb"). Applications use the same function for
/// their own shaders.
[[nodiscard]] MVX_GRAPHICS_EXPORT Result<QShader> loadShader(const QString& path);

} // namespace mvx
