// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mvx {

enum class Backend { Vulkan };

/// Initialization-time graphics settings (immutable once a device exists).
struct GraphicsConfig {
    Backend backend = Backend::Vulkan;
    std::string applicationName = "MVX";
    /// Request VK_LAYER_KHRONOS_validation if it is installed.
    bool validationEnabled = false;
    /// Index into the adapter list; -1 = automatic (prefers a discrete GPU).
    int adapterIndex = -1;
    /// File that persists compiled pipelines between runs (UTF-8 path; empty = off). Shader-heavy views create
    /// their pipelines much faster on the second run. Owned devices only.
    std::string pipelineCachePath;
    /// Label GPU work for debuggers such as RenderDoc (VK_EXT_debug_utils).
    bool debugMarkers = false;

    /// Windowing support. When rendering to a window the window system dictates which Vulkan
    /// extensions the instance needs (GLFW: glfwGetRequiredInstanceExtensions) ...
    std::vector<std::string> instanceExtensions;
    /// ... and extra device extensions, if any. VK_KHR_swapchain is enabled automatically.
    std::vector<std::string> deviceExtensions;
    /// Optional: restrict the queue family to one that can present to your windows, e.g. wrap
    /// glfwGetPhysicalDevicePresentationSupport. Arguments: VkInstance, VkPhysicalDevice, family index.
    std::function<bool(void*, void*, std::uint32_t)> queueFamilyCanPresent;
};

} // namespace mvx
