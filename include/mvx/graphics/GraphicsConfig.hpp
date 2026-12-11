// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <string>

namespace mvx {

enum class Backend { Vulkan };

/// Initialization-time graphics settings (immutable once a device exists).
struct GraphicsConfig {
    Backend backend = Backend::Vulkan;
    /// Request VK_LAYER_KHRONOS_validation if it is installed.
    bool validationEnabled = false;
    /// Index into the adapter list; -1 = automatic (prefers a discrete GPU).
    int adapterIndex = -1;
    /// Insert QRhi debug markers (visible in RenderDoc).
    bool debugMarkers = false;
};

} // namespace mvx
