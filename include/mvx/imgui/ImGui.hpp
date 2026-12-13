// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// Dear ImGui integration: show MVX render targets inside ImGui windows as images.
//
// Requires the ImGui Vulkan backend (imgui_impl_vulkan) to be initialised on the SAME VkDevice as
// MVX: build the GraphicsContext first, pass rhi::nativeDevice() handles to ImGui_ImplVulkan_Init,
// or have MVX adopt the device ImGui uses (GraphicsContext::adopt).

#include <memory>

#include <imgui.h>

#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/imgui/Export.hpp>

namespace mvx::imgui {

/// An MVX colour texture exposed to ImGui as an ImTextureID. Create one per displayed view and keep it
/// alive while ImGui may still draw it (destroy it before shutting ImGui_ImplVulkan down).
class MVX_IMGUI_EXPORT TextureView {
public:
    [[nodiscard]] static std::unique_ptr<TextureView> create(GraphicsContext& context);
    ~TextureView();
    TextureView(const TextureView&) = delete;
    TextureView& operator=(const TextureView&) = delete;

    /// Points the view at `texture` (single sampled; e.g. OffscreenTarget::colorTexture()). Call again
    /// whenever the texture was recreated (target resized). nullptr clears it.
    void setTexture(rhi::Texture* texture);

    /// Records the layout transition that lets ImGui sample the texture. Call once per frame, after the
    /// MVX frame that rendered it and BEFORE ImGui_ImplVulkan_RenderDrawData, with the command buffer
    /// that ImGui records into (outside a render pass).
    void prepare(void* vkCommandBuffer);

    /// The id to pass to ImGui::Image. 0 until setTexture() was called with a valid texture.
    [[nodiscard]] ImTextureID id() const noexcept { return m_id; }

private:
    TextureView() = default;
    GraphicsContext* m_context = nullptr;
    rhi::Texture* m_texture = nullptr;
    rhi::Sampler* m_sampler = nullptr;
    void* m_imageView = nullptr;
    ImTextureID m_id = 0;
};

/// Draws `view` filling the available content region (or `size`) of the current ImGui window and returns
/// the pixel size the widget occupies, so the caller can resize its OffscreenTarget to match.
/// Also reports mouse hover so the application can steer the camera only over the image.
struct ImageResult {
    ImVec2 size{0, 0};
    bool hovered = false;
};
MVX_IMGUI_EXPORT ImageResult image(const TextureView& view, ImVec2 size = ImVec2(0, 0));

} // namespace mvx::imgui
