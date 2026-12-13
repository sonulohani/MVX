// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Vulkan interop: access to the raw handles behind MVX's RHI objects, for applications that
// share a VkDevice with MVX (Dear ImGui's Vulkan backend, GLFW apps, Qt Quick, ...).
// This is the only public header of the graphics module that includes <vulkan/vulkan.h>.

#include <vulkan/vulkan.h>

#include <mvx/graphics/rhi/Rhi.hpp>

namespace mvx::rhi {

struct NativeDeviceInfo {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t queueFamilyIndex = 0;
};

struct NativeImageInfo {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;   ///< sampling view
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;   ///< layout MVX last left the image in
    std::uint32_t width = 0, height = 0;
};

[[nodiscard]] MVX_GRAPHICS_EXPORT NativeDeviceInfo nativeDevice(Device& device);
[[nodiscard]] MVX_GRAPHICS_EXPORT NativeImageInfo nativeImage(const Texture& texture);
[[nodiscard]] MVX_GRAPHICS_EXPORT VkSampler nativeSampler(const Sampler& sampler);
[[nodiscard]] MVX_GRAPHICS_EXPORT VkCommandBuffer nativeCommandBuffer(const CommandBuffer& cb);

/// Records a layout transition so `texture` can be sampled by commands the application records
/// afterwards into the same command buffer (outside a render pass). The texture ends up in
/// VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL.
MVX_GRAPHICS_EXPORT void transitionForSampling(CommandBuffer& cb, Texture& texture);

/// Tells MVX the layout the application left `texture` in (after native commands touched it).
MVX_GRAPHICS_EXPORT void setTextureLayout(Texture& texture, VkImageLayout layout);

} // namespace mvx::rhi
