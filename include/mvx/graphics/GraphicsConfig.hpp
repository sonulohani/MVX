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
