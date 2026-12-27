// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/PickSupport.hpp>

#include <algorithm>

namespace mvx {

Mat4 pickViewProjection(const RenderView& view, Point pixel)
{
    // Crop the final clip space to the pixel: x' = sx * (x - xc * w), and the same for y.
    const double w = view.width, h = view.height;
    const double xc = 2.0 * (pixel.x() + 0.5) / w - 1.0;
    const double yc = 2.0 * (pixel.y() + 0.5) / h - 1.0; // top-left origin, Vulkan clip space has y down
    Mat4 crop;
    crop.at(0, 0) = w;
    crop.at(0, 3) = -w * xc;
    crop.at(1, 1) = h;
    crop.at(1, 3) = -h * yc;
    Mat4 vp;
    for (std::size_t i = 0; i < 16; ++i)
        vp.m[i] = view.viewProjection.m[i];
    return crop * vp;
}

struct PickTarget::Impl {
    std::vector<RhiPtr<rhi::Texture>> colors;
    RhiPtr<rhi::Texture> depth;
    RhiPtr<rhi::RenderPassDescriptor> rp;
    RhiPtr<rhi::TextureRenderTarget> rt;
    std::uint32_t columns = 0;
    std::uint64_t bytes = 0;
};

PickTarget::PickTarget() : d(std::make_unique<Impl>()) {}
PickTarget::~PickTarget() = default;

bool PickTarget::ensure(GraphicsContext& gfx, std::uint32_t columns, const std::vector<rhi::Texture::Format>& formats)
{
    columns = std::clamp<std::uint32_t>(columns, 1u, kMaxColumns);
    if (d->rt && columns <= d->columns)
        return true;
    std::uint32_t width = 1;
    while (width < columns)
        width *= 2;
    width = std::min<std::uint32_t>(width, static_cast<std::uint32_t>(gfx.capabilities().maxTextureSize));

    rhi::Device* rhi = gfx.rhi();
    const Size size(static_cast<int>(width), 1);
    auto next = std::make_unique<Impl>();
    std::vector<rhi::ColorAttachment> attachments;
    for (const rhi::Texture::Format f : formats) {
        auto t = adopt(rhi->newTexture(f, size, 1, rhi::Texture::RenderTarget | rhi::Texture::UsedAsTransferSource));
        if (!t->create())
            return false;
        attachments.emplace_back(t.get());
        next->bytes += static_cast<std::uint64_t>(width) * rhi::Texture::bytesPerPixel(f);
        next->colors.push_back(std::move(t));
    }
    next->depth = adopt(rhi->newTexture(rhi::Texture::D32F, size, 1, rhi::Texture::RenderTarget));
    if (!next->depth->create())
        return false;
    next->bytes += static_cast<std::uint64_t>(width) * 4;
    rhi::TextureRenderTargetDescription desc;
    desc.setColorAttachments(std::move(attachments));
    desc.setDepthTexture(next->depth.get());
    next->rt = adopt(rhi->newTextureRenderTarget(desc));
    // A render pass descriptor made earlier stays compatible (same formats), so pipelines survive a resize.
    next->rp = d->rp ? std::move(d->rp) : adopt(next->rt->newCompatibleRenderPassDescriptor());
    next->rt->setRenderPassDescriptor(next->rp.get());
    if (!next->rt->create())
        return false;
    next->columns = width;
    d = std::move(next);
    return true;
}

void PickTarget::release() { d = std::make_unique<Impl>(); }
rhi::TextureRenderTarget* PickTarget::renderTarget() const noexcept { return d->rt.get(); }
rhi::RenderPassDescriptor* PickTarget::renderPassDescriptor() const noexcept { return d->rp.get(); }
std::uint32_t PickTarget::columns() const noexcept { return d->columns; }
std::uint64_t PickTarget::bytes() const noexcept { return d->bytes; }

void PickTarget::readBack(rhi::CommandBuffer* cb, std::function<void(const Texels&)> done)
{
    struct State {
        Texels texels;
        std::vector<rhi::ReadbackResult> results;
        std::size_t pending = 0;
        std::function<void(const Texels&)> done;
    };
    auto state = std::make_shared<State>();
    const std::size_t n = d->colors.size();
    state->texels.columns = d->columns;
    state->texels.attachments.resize(n);
    state->results.resize(n);
    state->pending = n;
    state->done = std::move(done);

    rhi::ResourceUpdateBatch* rb = d->rt->device()->nextResourceUpdateBatch();
    for (std::size_t i = 0; i < n; ++i) {
        rhi::ReadbackResult& r = state->results[i];
        const std::size_t expected =
            static_cast<std::size_t>(d->columns) * rhi::Texture::bytesPerPixel(d->colors[i]->format());
        // The callback owns the state (and so its ReadbackResult) until it runs; it is moved out before running.
        r.completed = [state, i, expected] {
            state->texels.attachments[i] = std::move(state->results[i].data);
            if (state->texels.attachments[i].size() < expected) {
                state->texels.failed = true;
                state->texels.attachments[i].assign(expected, 0);
            }
            if (--state->pending == 0)
                state->done(state->texels);
        };
        rb->readBackTexture(rhi::ReadbackDescription(d->colors[i].get()), &r);
    }
    cb->resourceUpdate(rb);
}

rhi::Buffer* PickBufferPool::acquire(rhi::Device* device, std::uint32_t bytes)
{
    const std::uint64_t frame = device->frameCount();
    for (Entry& e : m_entries) {
        if (e.frame != frame && e.buffer->size() >= bytes && e.buffer->device() == device) {
            e.frame = frame;
            return e.buffer.get();
        }
    }
    std::uint32_t capacity = 256;
    while (capacity < bytes)
        capacity *= 2;
    auto buffer = adopt(device->newBuffer(rhi::Buffer::Dynamic, m_usage, capacity));
    if (!buffer->create())
        return nullptr;
    rhi::Buffer* raw = buffer.get();
    m_entries.push_back({std::move(buffer), frame});
    return raw;
}

void PickBufferPool::release() { m_entries.clear(); }

std::uint64_t PickBufferPool::bytes() const noexcept
{
    std::uint64_t total = 0;
    for (const Entry& e : m_entries)
        total += e.buffer->size();
    return total;
}

} // namespace mvx
