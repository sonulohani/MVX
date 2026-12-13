// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "VkInternal.hpp"

#include <algorithm>

#include <mvx/graphics/rhi/Native.hpp>

namespace mvx::rhi {

SwapChain::SwapChain(Device* dev) : Resource(dev), d(std::make_unique<Impl>()) {}

SwapChain::~SwapChain() { destroy(); }

Size SwapChain::currentPixelSize() const
{
    return Size(static_cast<int>(d->extent.width), static_cast<int>(d->extent.height));
}

void SwapChain::destroy()
{
    if (!device())
        return;
    auto& dv = *device()->impl();
    if (dv.activeSwap == this)
        dv.activeSwap = nullptr;
    if (d->swapchain || !d->renderDone.empty()) {
        // The swap chain may still be presenting; wait for the queue before tearing it down.
        if (dv.device) {
            if (dv.lockQueue)
                dv.lockQueue();
            vkQueueWaitIdle(dv.queue);
            if (dv.unlockQueue)
                dv.unlockQueue();
        }
        for (auto s : d->renderDone)
            vkDestroySemaphore(dv.device, s, nullptr);
        for (auto s : d->acquire)
            vkDestroySemaphore(dv.device, s, nullptr);
        if (d->swapchain)
            vkDestroySwapchainKHR(dv.device, d->swapchain, nullptr);
    }
    *d = {};
}

bool SwapChain::create()
{
    if (!device() || !m_surface)
        return false;
    auto& dv = *device()->impl();
    auto surface = reinterpret_cast<VkSurfaceKHR>(m_surface);

    VkBool32 supported = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(dv.phys, dv.queueFamily, surface, &supported);
    if (!supported)
        return false;

    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(dv.phys, surface, &caps) != VK_SUCCESS)
        return false;
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return false;

    std::uint32_t n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(dv.phys, surface, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(dv.phys, surface, &n, formats.data());
    if (formats.empty())
        return false;
    VkSurfaceFormatKHR chosen = formats.front();
    for (VkFormat want : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM}) {
        auto it = std::find_if(formats.begin(), formats.end(), [&](const auto& f) { return f.format == want; });
        if (it != formats.end()) {
            chosen = *it;
            break;
        }
    }

    vkGetPhysicalDeviceSurfacePresentModesKHR(dv.phys, surface, &n, nullptr);
    std::vector<VkPresentModeKHR> modes(n);
    vkGetPhysicalDeviceSurfacePresentModesKHR(dv.phys, surface, &n, modes.data());
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!m_vsync) {
        for (auto want : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
            if (std::find(modes.begin(), modes.end(), want) != modes.end()) {
                mode = want;
                break;
            }
    }

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == 0xFFFFFFFFu) {
        extent.width = std::clamp(static_cast<std::uint32_t>(std::max(m_size.width(), 1)), caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(static_cast<std::uint32_t>(std::max(m_size.height(), 1)), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (extent.width == 0 || extent.height == 0)
        return false;   // minimised window

    VkSwapchainKHR old = d->swapchain;
    // Keep the old chain's semaphores/images until it is destroyed below.
    std::vector<VkSemaphore> oldRenderDone = std::move(d->renderDone);
    std::vector<VkSemaphore> oldAcquire = std::move(d->acquire);
    d->swapchain = VK_NULL_HANDLE;

    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = surface;
    ci.minImageCount = std::min(caps.maxImageCount ? caps.maxImageCount : 8u, caps.minImageCount + 1);
    ci.imageFormat = chosen.format;
    ci.imageColorSpace = chosen.colorSpace;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                                                                                           : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    ci.presentMode = mode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = old;

    VkSwapchainKHR created = VK_NULL_HANDLE;
    const VkResult r = vkCreateSwapchainKHR(dv.device, &ci, nullptr, &created);

    if (dv.lockQueue)
        dv.lockQueue();
    vkQueueWaitIdle(dv.queue);
    if (dv.unlockQueue)
        dv.unlockQueue();
    for (auto s : oldRenderDone)
        vkDestroySemaphore(dv.device, s, nullptr);
    for (auto s : oldAcquire)
        vkDestroySemaphore(dv.device, s, nullptr);
    if (old)
        vkDestroySwapchainKHR(dv.device, old, nullptr);
    if (r != VK_SUCCESS)
        return false;

    d->swapchain = created;
    d->surface = surface;
    d->format = chosen.format;
    d->extent = extent;
    std::uint32_t count = 0;
    vkGetSwapchainImagesKHR(dv.device, created, &count, nullptr);
    d->images.resize(count);
    vkGetSwapchainImagesKHR(dv.device, created, &count, d->images.data());
    d->layouts.assign(count, VK_IMAGE_LAYOUT_UNDEFINED);
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    d->renderDone.resize(count);
    for (auto& s : d->renderDone)
        vkCreateSemaphore(dv.device, &si, nullptr, &s);
    d->acquire.resize(dv.slotCount());
    for (auto& s : d->acquire)
        vkCreateSemaphore(dv.device, &si, nullptr, &s);
    d->acquired = false;
    d->outOfDate = false;
    m_size = Size(static_cast<int>(extent.width), static_cast<int>(extent.height));
    return true;
}

Device::FrameOpResult Device::beginFrame(SwapChain* sc, CommandBuffer** out)
{
    auto& dv = *d;
    if (dv.inFrame || !sc || !sc->impl()->swapchain || !dv.queue)
        return FrameOpError;
    auto& si = *sc->impl();
    dv.beginFrameCommon(Impl::FrameKind::Swap);
    FrameSlot& s = dv.slots[dv.currentSlot];

    const VkResult ar = vkAcquireNextImageKHR(dv.device, si.swapchain, UINT64_MAX, si.acquire[dv.currentSlot], VK_NULL_HANDLE, &si.imageIndex);
    if (ar == VK_ERROR_OUT_OF_DATE_KHR) {
        dv.inFrame = false;
        dv.frameKind = Impl::FrameKind::None;
        si.outOfDate = true;
        return FrameOpSwapChainOutOfDate;
    }
    if (ar != VK_SUCCESS && ar != VK_SUBOPTIMAL_KHR) {
        dv.inFrame = false;
        dv.frameKind = Impl::FrameKind::None;
        return ar == VK_ERROR_DEVICE_LOST ? FrameOpDeviceLost : FrameOpError;
    }
    si.acquired = true;
    si.acquireIndex = dv.currentSlot;

    vkResetCommandPool(dv.device, s.pool, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(s.cmd, &bi) != VK_SUCCESS) {
        dv.inFrame = false;
        return FrameOpError;
    }
    dv.activeCmd = s.cmd;
    dv.activeSwap = sc;
    if (!dv.cb)
        dv.cb.reset(new CommandBuffer(this));
    dv.cb->impl()->dev = d.get();
    dv.cb->impl()->cmd = s.cmd;
    *out = dv.cb.get();
    return FrameOpSuccess;
}

void SwapChain::blit(CommandBuffer* cb, Texture* source)
{
    if (!cb || !source || !d->acquired || !source->impl()->image)
        return;
    VkCommandBuffer cmd = cb->impl()->cmd;
    BarrierBatch bb;
    bb.transition(*source->impl(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    // Swap chain image: tracked separately (it is not a Texture).
    VkImageMemoryBarrier ib{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    ib.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    ib.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    ib.oldLayout = d->layouts[d->imageIndex];
    ib.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ib.image = d->images[d->imageIndex];
    ib.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    // Source transition + the global barrier go first, then the swap chain image barrier.
    bb.flush(cmd);
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &ib);
    d->layouts[d->imageIndex] = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;

    VkImageBlit region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.srcOffsets[1] = {source->pixelSize().width(), source->pixelSize().height(), 1};
    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstOffsets[1] = {static_cast<std::int32_t>(d->extent.width), static_cast<std::int32_t>(d->extent.height), 1};
    const bool sameSize = static_cast<std::uint32_t>(source->pixelSize().width()) == d->extent.width &&
                          static_cast<std::uint32_t>(source->pixelSize().height()) == d->extent.height;
    vkCmdBlitImage(cmd, source->impl()->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, d->images[d->imageIndex],
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, sameSize ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
}

Device::FrameOpResult Device::endFrame(SwapChain* sc)
{
    auto& dv = *d;
    if (!dv.inFrame || dv.frameKind != Impl::FrameKind::Swap || !sc || dv.activeSwap != sc)
        return FrameOpError;
    auto& si = *sc->impl();
    FrameSlot& s = dv.slots[dv.currentSlot];
    VkCommandBuffer cmd = s.cmd;

    VkImageMemoryBarrier ib{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    ib.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    ib.dstAccessMask = 0;
    ib.oldLayout = si.layouts[si.imageIndex];
    ib.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ib.image = si.images[si.imageIndex];
    ib.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &ib);
    si.layouts[si.imageIndex] = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    dv.inFrame = false;
    dv.frameKind = Impl::FrameKind::None;
    dv.activeSwap = nullptr;
    si.acquired = false;
    if (vkEndCommandBuffer(cmd) != VK_SUCCESS)
        return FrameOpError;

    if (dv.lockQueue)
        dv.lockQueue();
    VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    sub.waitSemaphoreCount = 1;
    sub.pWaitSemaphores = &si.acquire[si.acquireIndex];
    sub.pWaitDstStageMask = &waitStage;
    sub.commandBufferCount = 1;
    sub.pCommandBuffers = &cmd;
    sub.signalSemaphoreCount = 1;
    sub.pSignalSemaphores = &si.renderDone[si.imageIndex];
    vkResetFences(dv.device, 1, &s.fence);
    VkResult r = vkQueueSubmit(dv.queue, 1, &sub, s.fence);
    if (r == VK_SUCCESS) {
        s.submitted = true;
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &si.renderDone[si.imageIndex];
        pi.swapchainCount = 1;
        pi.pSwapchains = &si.swapchain;
        pi.pImageIndices = &si.imageIndex;
        r = vkQueuePresentKHR(dv.queue, &pi);
    }
    if (dv.unlockQueue)
        dv.unlockQueue();
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) {
        si.outOfDate = true;
        return FrameOpSwapChainOutOfDate;
    }
    if (r == VK_ERROR_DEVICE_LOST)
        return FrameOpDeviceLost;
    return r == VK_SUCCESS ? FrameOpSuccess : FrameOpError;
}

} // namespace mvx::rhi
