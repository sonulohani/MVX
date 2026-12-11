// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <mvx/qtquick/Export.hpp>

namespace mvx::qtquick {

/// Registers `Session`, `SceneWindow`, `MeshView`, `CSGVisualizer` and `OrbitCameraController`
/// with the QML engine under `uri` (default "MVX.QtQuick"). Call once, before
/// loading QML. Uses explicit registration so the library needs no QML plugin.
MVX_QTQUICK_EXPORT void registerQmlTypes(const char* uri = "MVX.QtQuick", int major = 1, int minor = 0);

} // namespace mvx::qtquick
