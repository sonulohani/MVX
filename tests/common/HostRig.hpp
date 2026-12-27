// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <vector>

#include <vulkan/vulkan.h>

#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/graphics/rhi/Native.hpp>

namespace mvx::test {

/// A host application's command buffers: records hosted frames into its own VkCommandBuffers and submits
/// them itself, keeping up to kRing frames in flight.
class HostRig {
public:
    static constexpr int kRing = 3;

    explicit HostRig(GraphicsContext& hosted, const rhi::NativeDeviceInfo& n) : m_ctx(hosted), m_n(n)
    {
        VkCommandPoolCreateInfo pi{};
        pi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pi.queueFamilyIndex = n.queueFamilyIndex;
        if (vkCreateCommandPool(n.device, &pi, nullptr, &m_pool) != VK_SUCCESS)
            return;
        VkCommandBufferAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = m_pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = kRing;
        if (vkAllocateCommandBuffers(n.device, &ai, m_cmds) != VK_SUCCESS)
            return;
        for (auto& f : m_fences) {
            VkFenceCreateInfo fi{};
        fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
            fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            if (vkCreateFence(n.device, &fi, nullptr, &f) != VK_SUCCESS)
                return;
        }
        m_ok = true;
    }
    ~HostRig()
    {
        vkDeviceWaitIdle(m_n.device);
        for (auto f : m_fences)
            if (f)
                vkDestroyFence(m_n.device, f, nullptr);
        if (m_pool)
            vkDestroyCommandPool(m_n.device, m_pool, nullptr);
    }
    [[nodiscard]] bool ok() const { return m_ok; }

    /// One host frame: `record(cb)` runs between beginHostedFrame and endHostedFrame.
    template<class F>
    bool frame(F&& record)
    {
        return frames({&m_ctx}, [&](std::size_t, rhi::CommandBuffer* cb) { record(cb); });
    }

    /// One host frame with several views (contexts over one device) recording into the same command buffer,
    /// one after the other: `record(viewIndex, cb)` runs between that view's begin/endHostedFrame.
    template<class F>
    bool frames(const std::vector<GraphicsContext*>& views, F&& record)
    {
        const int i = m_next++ % kRing;
        vkWaitForFences(m_n.device, 1, &m_fences[i], VK_TRUE, UINT64_MAX);
        vkResetFences(m_n.device, 1, &m_fences[i]);
        vkResetCommandBuffer(m_cmds[i], 0);
        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (vkBeginCommandBuffer(m_cmds[i], &bi) != VK_SUCCESS)
            return false;
        for (std::size_t v = 0; v < views.size(); ++v) {
            auto cb = views[v]->beginHostedFrame(m_cmds[i]);
            if (!cb)
                return false;
            record(v, cb.value());
            if (!views[v]->endHostedFrame())
                return false;
        }
        if (vkEndCommandBuffer(m_cmds[i]) != VK_SUCCESS)
            return false;
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &m_cmds[i];
        return vkQueueSubmit(m_n.queue, 1, &si, m_fences[i]) == VK_SUCCESS;
    }
    void waitIdle() { vkQueueWaitIdle(m_n.queue); }

private:
    GraphicsContext& m_ctx;
    rhi::NativeDeviceInfo m_n;
    VkCommandPool m_pool = VK_NULL_HANDLE;
    VkCommandBuffer m_cmds[kRing] = {};
    VkFence m_fences[kRing] = {};
    int m_next = 0;
    bool m_ok = false;
};

} // namespace mvx::test
