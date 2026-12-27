// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "VkInternal.hpp"
#include <mvx/core/Profiler.hpp>

#include <algorithm>

#include <mvx/graphics/rhi/Native.hpp>

namespace mvx::rhi {

// ---------------------------------------------------------------- barriers ---

void BarrierBatch::transition(Texture::Impl& tex, VkImageLayout newLayout)
{
    if (!tex.image || tex.layout == newLayout)
        return;
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = tex.layout;
    b.newLayout = newLayout;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = tex.image;
    b.subresourceRange = {tex.aspect, 0, 1, 0, 1};
    m_barriers.push_back(b);
    tex.layout = newLayout;
}

void BarrierBatch::flush(VkCommandBuffer cmd, VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage)
{
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 1, &mb, 0, nullptr, static_cast<std::uint32_t>(m_barriers.size()),
                         m_barriers.data());
    m_barriers.clear();
}

void memoryBarrier(VkCommandBuffer cmd, VkPipelineStageFlags srcStage, VkAccessFlags srcAccess,
                   VkPipelineStageFlags dstStage, VkAccessFlags dstAccess)
{
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = srcAccess;
    mb.dstAccessMask = dstAccess;
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 1, &mb, 0, nullptr, 0, nullptr);
}

void transitionForSampling(CommandBuffer& cb, Texture& texture)
{
    BarrierBatch bb;
    bb.transition(*texture.impl(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    bb.flush(cb.impl()->cmd);
}

VkCommandBuffer nativeCommandBuffer(const CommandBuffer& cb) { return cb.impl()->cmd; }

// ----------------------------------------------------------------- batches ---

ResourceUpdateBatch::ResourceUpdateBatch(Device* dev) : m_device(dev), d(std::make_unique<Impl>()) {}
ResourceUpdateBatch::~ResourceUpdateBatch() = default;

void ResourceUpdateBatch::uploadStaticBuffer(Buffer* buf, const void* data)
{
    uploadStaticBuffer(buf, 0, buf->size(), data);
}

void ResourceUpdateBatch::uploadStaticBuffer(Buffer* buf, std::uint32_t offset, std::uint32_t size, const void* data)
{
    if (!buf || !data || size == 0)
        return;
    const auto* p = static_cast<const std::uint8_t*>(data);
    d->bufferUploads.push_back({buf, offset, std::vector<std::uint8_t>(p, p + size), false});
}

void ResourceUpdateBatch::updateDynamicBuffer(Buffer* buf, std::uint32_t offset, std::uint32_t size, const void* data)
{
    if (!buf || !data || size == 0)
        return;
    const auto* p = static_cast<const std::uint8_t*>(data);
    d->bufferUploads.push_back({buf, offset, std::vector<std::uint8_t>(p, p + size), true});
}

void ResourceUpdateBatch::uploadTexture(Texture* tex, const TextureUploadDescription& desc)
{
    if (tex && !desc.entries().empty())
        d->textureUploads.push_back({tex, desc});
}

void ResourceUpdateBatch::uploadTexture(Texture* tex, TextureUploadDescription&& desc)
{
    if (tex && !desc.entries().empty())
        d->textureUploads.push_back({tex, std::move(desc)});
}

void ResourceUpdateBatch::readBackTexture(const ReadbackDescription& desc, ReadbackResult* result)
{
    if (desc.texture && result)
        d->textureReads.push_back({desc, result});
}

void ResourceUpdateBatch::readBackBuffer(Buffer* buf, std::uint32_t offset, std::uint32_t size, ReadbackResult* result)
{
    if (buf && result)
        d->bufferReads.push_back({buf, offset, size, result});
}

void ResourceUpdateBatch::release()
{
    d->clear();
    if (d->inUse) {
        d->inUse = false;
        m_device->impl()->freeBatches.push_back(this);
    }
}

namespace {

constexpr std::uint32_t kStagingAlign = 16;

std::uint32_t slotOffset(const Device::Impl& dv, const Buffer& b)
{
    const auto* bi = b.impl();
    return bi->slots > 1 ? dv.currentSlot * bi->slotStride : 0;
}

} // namespace

void executeBatch(Device::Impl& dv, VkCommandBuffer cmd, ResourceUpdateBatch* batch)
{
    if (!batch)
        return;
    auto& b = *batch->impl();

    // ---- dynamic buffers: straight into the current slot's host-visible memory
    std::vector<ResourceUpdateBatch::Impl::BufferUpload*> staticUploads;
    for (auto& u : b.bufferUploads) {
        auto* bi = u.buffer->impl();
        if (!bi->alloc.buffer)
            continue;
        if (u.dynamic) {
            if (!bi->alloc.mem.mapped || u.offset + u.data.size() > u.buffer->size())
                continue;
            std::memcpy(static_cast<char*>(bi->alloc.mem.mapped) + slotOffset(dv, *u.buffer) + u.offset, u.data.data(), u.data.size());
        } else if (u.offset + u.data.size() <= u.buffer->size()) {
            staticUploads.push_back(&u);
        }
    }

    // ---- staging memory for static uploads and texture uploads
    std::size_t stagingSize = 0;
    auto reserve = [&](std::size_t bytes) {
        const std::size_t at = (stagingSize + kStagingAlign - 1) / kStagingAlign * kStagingAlign;
        stagingSize = at + bytes;
        return at;
    };
    struct BufCopy {
        VkBuffer dst;
        VkDeviceSize dstOffset;
        std::size_t src;
        std::size_t size;
        const std::uint8_t* data;
    };
    std::vector<BufCopy> bufCopies;
    for (auto* u : staticUploads)
        bufCopies.push_back({u->buffer->impl()->alloc.buffer, u->offset, reserve(u->data.size()), u->data.size(), u->data.data()});

    struct TexCopy {
        Texture* tex;
        VkBufferImageCopy region;
        std::size_t src;
        std::size_t size;
        const std::uint8_t* data;
    };
    std::vector<TexCopy> texCopies;
    std::vector<Texture*> uploadedTextures;
    for (auto& tu : b.textureUploads) {
        Texture* tex = tu.texture;
        if (!tex->impl()->image)
            continue;
        const bool threeD = (tex->flags() & Texture::ThreeDimensional) != 0;
        const std::size_t bpp = static_cast<std::size_t>(Texture::bytesPerPixel(tex->format()));
        for (const auto& e : tu.desc.entries()) {
            const auto& sub = e.description;
            const Size src = sub.sourceSize().isValid() && !sub.sourceSize().isEmpty() ? sub.sourceSize() : tex->pixelSize();
            const std::size_t need = static_cast<std::size_t>(src.width()) * static_cast<std::size_t>(src.height()) * bpp;
            if (sub.data().size() < need || e.level != 0)
                continue;
            const Point dst = sub.destinationTopLeft();
            VkBufferImageCopy r{};
            r.bufferRowLength = static_cast<std::uint32_t>(src.width());
            r.imageSubresource = {tex->impl()->aspect, 0, threeD ? 0u : static_cast<std::uint32_t>(e.layer), 1};
            r.imageOffset = {dst.x(), dst.y(), threeD ? e.layer : 0};
            r.imageExtent = {static_cast<std::uint32_t>(src.width()), static_cast<std::uint32_t>(src.height()), 1};
            texCopies.push_back({tex, r, reserve(need), need, sub.data().data()});
        }
        if (std::find(uploadedTextures.begin(), uploadedTextures.end(), tex) == uploadedTextures.end())
            uploadedTextures.push_back(tex);
    }

    if (stagingSize > 0) {
        Device::Impl::StagingBuffer pooled;
        bool stagingOk;
        {
            MVX_PROFILE_ZONE("gpu.stagingAlloc");
            stagingOk = dv.acquireStaging(stagingSize, pooled);
        }
        if (stagingOk) {
            const BufferAlloc& staging = pooled.alloc;
            MVX_PROFILE_ZONE("gpu.stagingFill");
            auto* mem = static_cast<std::uint8_t*>(staging.mem.mapped);
            for (const auto& c : bufCopies)
                std::memcpy(mem + c.src, c.data, c.size);
            for (const auto& c : texCopies)
                std::memcpy(mem + c.src, c.data, c.size);

            // Textures to TRANSFER_DST, everything else ordered before the copies.
            BarrierBatch bb;
            for (Texture* t : uploadedTextures)
                bb.transition(*t->impl(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            bb.flush(cmd);
            for (const auto& c : bufCopies) {
                const VkBufferCopy r{c.src, c.dstOffset, c.size};
                vkCmdCopyBuffer(cmd, staging.buffer, c.dst, 1, &r);
            }
            for (auto& c : texCopies) {
                c.region.bufferOffset = c.src;
                vkCmdCopyBufferToImage(cmd, staging.buffer, c.tex->impl()->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c.region);
            }
            BarrierBatch after;
            for (Texture* t : uploadedTextures)
                after.transition(*t->impl(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            after.flush(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
            dv.retireStaging(pooled);
        }
    }

    // ---- readbacks
    FrameSlot& slot = dv.slots[dv.currentSlot];
    if (!b.textureReads.empty() || !b.bufferReads.empty()) {
        struct TexRead {
            Texture* tex;
            VkImageLayout prev;
            BufferAlloc buf;
            std::uint32_t bytes;
            ReadbackResult* result;
            VkDeviceSize capacity = 0;
        };
        std::vector<TexRead> reads;
        BarrierBatch bb;
        for (auto& r : b.textureReads) {
            Texture* t = r.desc.texture;
            if (!t->impl()->image || t->sampleCount() > 1)
                continue;
            const std::uint32_t bytes = static_cast<std::uint32_t>(t->pixelSize().width()) *
                                        static_cast<std::uint32_t>(t->pixelSize().height()) *
                                        static_cast<std::uint32_t>(Texture::bytesPerPixel(t->format()));
            TexRead tr{t, t->impl()->layout, {}, bytes, r.result};
            ReadbackPending pooled;
            if (!dv.acquireReadback(bytes, pooled))
                continue;
            tr.buf = pooled.buffer;
            tr.capacity = pooled.capacity;
            bb.transition(*t->impl(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            reads.push_back(tr);
        }
        bb.flush(cmd);
        BarrierBatch back;
        for (auto& tr : reads) {
            VkBufferImageCopy region{};
            region.imageSubresource = {tr.tex->impl()->aspect & ~VK_IMAGE_ASPECT_STENCIL_BIT, 0, 0, 1};
            region.imageExtent = {static_cast<std::uint32_t>(tr.tex->pixelSize().width()),
                                  static_cast<std::uint32_t>(tr.tex->pixelSize().height()), 1};
            vkCmdCopyImageToBuffer(cmd, tr.tex->impl()->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, tr.buf.buffer, 1, &region);
            if (tr.prev != VK_IMAGE_LAYOUT_UNDEFINED)
                back.transition(*tr.tex->impl(), tr.prev);
            ReadbackPending p;
            p.buffer = tr.buf;
            p.capacity = tr.capacity;
            p.byteSize = tr.bytes;
            p.format = tr.tex->format();
            p.pixelSize = tr.tex->pixelSize();
            p.result = tr.result;
            slot.readbacks.push_back(p);
        }
        for (auto& r : b.bufferReads) {
            if (!r.buffer->impl()->alloc.buffer)
                continue;
            ReadbackPending p;
            if (!dv.acquireReadback(r.size, p))
                continue;
            const VkBufferCopy region{slotOffset(dv, *r.buffer) + r.offset, 0, r.size};
            vkCmdCopyBuffer(cmd, r.buffer->impl()->alloc.buffer, p.buffer.buffer, 1, &region);
            p.byteSize = r.size;
            p.result = r.result;
            slot.readbacks.push_back(p);
        }
        back.flush(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        // the copies must be visible to the host when the frame's fence signals
        memoryBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                      VK_ACCESS_HOST_READ_BIT);
    }

    batch->release();
}

// ------------------------------------------------------------ CommandBuffer ---

CommandBuffer::CommandBuffer(Device* dev) : d(std::make_unique<Impl>())
{
    d->dev = dev->impl();
}

CommandBuffer::~CommandBuffer() = default;

bool CommandBuffer::inPass() const noexcept { return d->inPass; }

bool CommandBuffer::beginTimer()
{
    Device::Impl& dv = *d->dev;
    if (d->inPass || !dv.inFrame || !dv.props.limits.timestampComputeAndGraphics)
        return false;
    FrameSlot& slot = dv.slots[dv.currentSlot];
    if (slot.queriesUsed + 2 > Device::Impl::kTimerQueries)
        return false;
    if (!slot.queries) {
        VkQueryPoolCreateInfo ci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        ci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        ci.queryCount = Device::Impl::kTimerQueries;
        if (vkCreateQueryPool(dv.device, &ci, nullptr, &slot.queries) != VK_SUCCESS)
            return false;
    }
    d->timerQuery = slot.queriesUsed;
    slot.queriesUsed += 2;
    vkCmdResetQueryPool(d->cmd, slot.queries, d->timerQuery, 2);
    vkCmdWriteTimestamp(d->cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, slot.queries, d->timerQuery);
    return true;
}

void CommandBuffer::endTimer(ReadbackResult* result)
{
    Device::Impl& dv = *d->dev;
    if (d->inPass || !dv.inFrame || !result)
        return;
    FrameSlot& slot = dv.slots[dv.currentSlot];
    vkCmdWriteTimestamp(d->cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, slot.queries, d->timerQuery + 1);
    slot.timers.push_back({d->timerQuery, result});
}

void CommandBuffer::resourceUpdate(ResourceUpdateBatch* batch)
{
    if (batch)
        executeBatch(*d->dev, d->cmd, batch);
}

void CommandBuffer::beginPass(TextureRenderTarget* rt, Color clearColor, DepthStencilClearValue clearDs,
                              ResourceUpdateBatch* updates)
{
    if (updates)
        executeBatch(*d->dev, d->cmd, updates);
    d->inPass = true;
    d->rt = rt;
    d->clearColor = clearColor;
    d->clearDepthStencil = clearDs;
    d->commands.clear();
    d->sampled.clear();
    d->curPipeline = nullptr;
    d->curSrb = nullptr;
}

void CommandBuffer::setGraphicsPipeline(GraphicsPipeline* ps)
{
    if (!d->inPass || !ps || !ps->impl()->pipeline)
        return;
    d->curPipeline = ps;
    d->commands.emplace_back(CmdBindPipeline{ps->impl()->pipeline, ps->impl()->layout});
}

namespace {

std::vector<std::uint32_t> dynamicOffsetsFor(const Device::Impl& dv, const ShaderResourceBindings::Impl& srb, int count,
                                             const CommandBuffer::DynamicOffset* offsets)
{
    std::vector<std::uint32_t> out;
    out.reserve(srb.dynamics.size());
    for (const auto& dyn : srb.dynamics) {
        std::uint32_t off = dyn.buffer ? slotOffset(dv, *dyn.buffer) : 0;
        if (dyn.userOffset) {
            for (int i = 0; i < count; ++i)
                if (offsets[i].binding == dyn.binding)
                    off += offsets[i].offset;
        }
        out.push_back(off);
    }
    return out;
}

} // namespace

void CommandBuffer::setShaderResources(ShaderResourceBindings* srb, int count, const DynamicOffset* offsets)
{
    if (!srb) {
        if (d->inPass && d->curPipeline)
            srb = d->curPipeline->impl()->srb;
        else if (d->inCompute && d->curCompute)
            srb = d->curCompute->impl()->srb;
    }
    if (!srb)
        return;
    if (!srb->impl()->set) {
        if (srb->impl()->invalidated)
            d->dev->warn("ShaderResourceBindings '" + srb->name() + "' bound after a buffer, texture or sampler it "
                         "references was deleted or recreated; the bind is skipped (call create() again)");
        return;
    }
    const auto& si = *srb->impl();
    auto dynOffsets = dynamicOffsetsFor(*d->dev, si, count, offsets);
    if (d->inPass) {
        d->curSrb = srb;
        for (Texture* t : si.textures)
            if (std::find(d->sampled.begin(), d->sampled.end(), t) == d->sampled.end())
                d->sampled.push_back(t);
        d->commands.emplace_back(CmdBindSet{si.pipelineLayout, si.set, std::move(dynOffsets)});
    } else if (d->inCompute) {
        BarrierBatch bb;
        for (Texture* t : si.textures)
            bb.transition(*t->impl(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        bb.flush(d->cmd);
        vkCmdBindDescriptorSets(d->cmd, VK_PIPELINE_BIND_POINT_COMPUTE, si.pipelineLayout, 0, 1, &si.set,
                                static_cast<std::uint32_t>(dynOffsets.size()), dynOffsets.data());
    }
}

void CommandBuffer::setVertexInput(int startBinding, int bindingCount, const VertexInput* bindings, Buffer* indexBuf,
                                   std::uint32_t indexOffset, IndexFormat indexFormat)
{
    if (!d->inPass)
        return;
    CmdBindVertex v;
    v.first = static_cast<std::uint32_t>(startBinding);
    for (int i = 0; i < bindingCount; ++i) {
        Buffer* buf = bindings[i].first;
        v.buffers.push_back(buf->impl()->alloc.buffer);
        v.offsets.push_back(slotOffset(*d->dev, *buf) + bindings[i].second);
    }
    if (bindingCount > 0)
        d->commands.emplace_back(std::move(v));
    if (indexBuf)
        d->commands.emplace_back(CmdBindIndex{indexBuf->impl()->alloc.buffer, slotOffset(*d->dev, *indexBuf) + indexOffset,
                                              indexFormat == IndexUInt16 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32});
}

void CommandBuffer::setViewport(const Viewport& vp)
{
    if (d->inPass)
        d->commands.emplace_back(CmdViewport{{vp.x, vp.y, vp.width, vp.height, vp.minDepth, vp.maxDepth}});
}

void CommandBuffer::setScissor(const Scissor& sc)
{
    if (d->inPass)
        d->commands.emplace_back(CmdScissor{{{sc.x, sc.y}, {static_cast<std::uint32_t>(std::max(sc.width, 0)),
                                                           static_cast<std::uint32_t>(std::max(sc.height, 0))}}});
}

void CommandBuffer::draw(std::uint32_t vertexCount, std::uint32_t instanceCount, std::uint32_t firstVertex,
                         std::uint32_t firstInstance)
{
    if (d->inPass)
        d->commands.emplace_back(CmdDraw{vertexCount, instanceCount, firstVertex, firstInstance});
}

void CommandBuffer::drawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount, std::uint32_t firstIndex,
                                std::int32_t vertexOffset, std::uint32_t firstInstance)
{
    if (d->inPass)
        d->commands.emplace_back(CmdDrawIndexed{indexCount, instanceCount, firstIndex, vertexOffset, firstInstance});
}

namespace {

struct Replay {
    VkCommandBuffer cmd;
    void operator()(const CmdBindPipeline& c) const { vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pipeline); }
    void operator()(const CmdBindSet& c) const
    {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, c.layout, 0, 1, &c.set,
                                static_cast<std::uint32_t>(c.offsets.size()), c.offsets.data());
    }
    void operator()(const CmdBindVertex& c) const
    {
        vkCmdBindVertexBuffers(cmd, c.first, static_cast<std::uint32_t>(c.buffers.size()), c.buffers.data(), c.offsets.data());
    }
    void operator()(const CmdBindIndex& c) const { vkCmdBindIndexBuffer(cmd, c.buffer, c.offset, c.type); }
    void operator()(const CmdViewport& c) const { vkCmdSetViewport(cmd, 0, 1, &c.vp); }
    void operator()(const CmdScissor& c) const { vkCmdSetScissor(cmd, 0, 1, &c.rect); }
    void operator()(const CmdDraw& c) const { vkCmdDraw(cmd, c.vertexCount, c.instanceCount, c.firstVertex, c.firstInstance); }
    void operator()(const CmdDrawIndexed& c) const
    {
        vkCmdDrawIndexed(cmd, c.indexCount, c.instanceCount, c.firstIndex, c.vertexOffset, c.firstInstance);
    }
};

} // namespace

void CommandBuffer::endPass(ResourceUpdateBatch* updates)
{
    if (!d->inPass)
        return;
    d->inPass = false;
    TextureRenderTarget* rt = d->rt;
    if (rt && rt->impl()->framebuffer && rt->renderPassDescriptor()) {
        const auto& ri = *rt->impl();
        BarrierBatch bb;
        for (Texture* t : ri.colorTextures)
            bb.transition(*t->impl(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        for (Texture* t : ri.resolveTextures)
            bb.transition(*t->impl(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        if (ri.depthTexture)
            bb.transition(*ri.depthTexture->impl(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        for (Texture* t : d->sampled) {
            const bool isAttachment = std::find(ri.colorTextures.begin(), ri.colorTextures.end(), t) != ri.colorTextures.end() ||
                                      std::find(ri.resolveTextures.begin(), ri.resolveTextures.end(), t) != ri.resolveTextures.end() ||
                                      t == ri.depthTexture;
            if (!isAttachment)
                bb.transition(*t->impl(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        bb.flush(d->cmd);

        std::vector<VkClearValue> clears(ri.attachmentCount);
        for (std::uint32_t i = 0; i < ri.colorCount; ++i)
            clears[i].color = {{d->clearColor.r, d->clearColor.g, d->clearColor.b, d->clearColor.a}};
        if (ri.hasDepth)
            clears[ri.attachmentCount - 1].depthStencil = {d->clearDepthStencil.depth, d->clearDepthStencil.stencil};

        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        bi.renderPass = rt->renderPassDescriptor()->impl()->renderPass;
        bi.framebuffer = ri.framebuffer;
        bi.renderArea = {{0, 0}, {static_cast<std::uint32_t>(rt->pixelSize().width()), static_cast<std::uint32_t>(rt->pixelSize().height())}};
        bi.clearValueCount = static_cast<std::uint32_t>(clears.size());
        bi.pClearValues = clears.data();
        vkCmdBeginRenderPass(d->cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
        {   // Pipelines use dynamic viewport/scissor: start every pass with the full target.
            const VkViewport vp{0.f, 0.f, static_cast<float>(bi.renderArea.extent.width),
                                static_cast<float>(bi.renderArea.extent.height), 0.f, 1.f};
            vkCmdSetViewport(d->cmd, 0, 1, &vp);
            vkCmdSetScissor(d->cmd, 0, 1, &bi.renderArea);
        }
        const Replay replay{d->cmd};
        for (const auto& c : d->commands)
            std::visit(replay, c);
        vkCmdEndRenderPass(d->cmd);
    }
    d->commands.clear();
    d->sampled.clear();
    d->rt = nullptr;
    if (updates)
        executeBatch(*d->dev, d->cmd, updates);
}

void CommandBuffer::beginComputePass(ResourceUpdateBatch* updates)
{
    if (updates)
        executeBatch(*d->dev, d->cmd, updates);
    d->inCompute = true;
    d->curCompute = nullptr;
}

void CommandBuffer::setComputePipeline(ComputePipeline* ps)
{
    if (!d->inCompute || !ps || !ps->impl()->pipeline)
        return;
    d->curCompute = ps;
    vkCmdBindPipeline(d->cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ps->impl()->pipeline);
}

void CommandBuffer::dispatch(int x, int y, int z)
{
    if (d->inCompute)
        vkCmdDispatch(d->cmd, static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), static_cast<std::uint32_t>(z));
}

void CommandBuffer::endComputePass(ResourceUpdateBatch* updates)
{
    if (!d->inCompute)
        return;
    d->inCompute = false;
    d->curCompute = nullptr;
    memoryBarrier(d->cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                  VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    if (updates)
        executeBatch(*d->dev, d->cmd, updates);
}

} // namespace mvx::rhi
