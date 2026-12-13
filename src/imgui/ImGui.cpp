// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/imgui/ImGui.hpp>

#include <vulkan/vulkan.h>
#include <imgui_impl_vulkan.h>

#include <mvx/graphics/rhi/Native.hpp>

namespace mvx::imgui {

std::unique_ptr<TextureView> TextureView::create(GraphicsContext& context)
{
    std::unique_ptr<TextureView> v(new TextureView);
    v->m_context = &context;
    v->m_sampler = context.rhi()->newSampler(rhi::Sampler::Linear, rhi::Sampler::Linear, rhi::Sampler::None,
                                             rhi::Sampler::ClampToEdge, rhi::Sampler::ClampToEdge);
    if (!v->m_sampler->create())
        return nullptr;
    return v;
}

TextureView::~TextureView()
{
    setTexture(nullptr);
    if (m_sampler)
        m_sampler->deleteLater();
}

void TextureView::setTexture(rhi::Texture* texture)
{
    if (m_id) {
        ImGui_ImplVulkan_RemoveTexture(reinterpret_cast<VkDescriptorSet>(static_cast<std::uintptr_t>(m_id)));
        m_id = 0;
    }
    m_texture = texture;
    m_imageView = nullptr;
    if (!texture)
        return;
    const rhi::NativeImageInfo info = rhi::nativeImage(*texture);
    if (!info.view)
        return;
    m_imageView = info.view;
    const VkDescriptorSet set = ImGui_ImplVulkan_AddTexture(rhi::nativeSampler(*m_sampler), info.view,
                                                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    m_id = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(set));
}

void TextureView::prepare(void* vkCommandBuffer)
{
    if (!m_texture)
        return;
    const rhi::NativeImageInfo info = rhi::nativeImage(*m_texture);
    if (info.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        return;
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    b.oldLayout = info.layout;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = info.image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(static_cast<VkCommandBuffer>(vkCommandBuffer), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &b);
    rhi::setTextureLayout(*m_texture, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

ImageResult image(const TextureView& view, ImVec2 size)
{
    if (size.x <= 0 || size.y <= 0)
        size = ImGui::GetContentRegionAvail();
    size.x = size.x < 1 ? 1 : size.x;
    size.y = size.y < 1 ? 1 : size.y;
    if (view.id())
        ImGui::Image(view.id(), size);
    else
        ImGui::Dummy(size);
    return {size, ImGui::IsItemHovered()};
}

} // namespace mvx::imgui
