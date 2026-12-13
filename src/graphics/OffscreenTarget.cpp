// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/graphics/OffscreenTarget.hpp>

#include <algorithm>

#include <mvx/graphics/GraphicsContext.hpp>

namespace mvx {

Result<std::unique_ptr<OffscreenTarget>>
OffscreenTarget::create(GraphicsContext& ctx, Size size, rhi::Texture::Format format, int sampleCount)
{
    if (size.isEmpty() || size.width() > ctx.capabilities().maxTextureSize ||
        size.height() > ctx.capabilities().maxTextureSize)
        return makeError(ErrorCode::InvalidArgument, "invalid offscreen target size");
    if (format != rhi::Texture::RGBA8 && format != rhi::Texture::BGRA8)
        return makeError(ErrorCode::Unsupported, "offscreen colour format must be RGBA8 or BGRA8 for now");

    rhi::Device* dev = ctx.rhi();
    std::unique_ptr<OffscreenTarget> t(new OffscreenTarget);
    t->m_shared = ctx.sharedResources();
    t->m_size = size;

    t->m_color = adopt(dev->newTexture(format, size, 1, rhi::Texture::RenderTarget | rhi::Texture::UsedAsTransferSource));
    if (!t->m_color->create())
        return makeError(ErrorCode::ResourceCreationFailed, "offscreen colour texture creation failed");
    t->m_colorRaw = t->m_color.get();
    if (auto r = t->createDepthAndTargets(ctx, sampleCount); !r)
        return r.error();
    return t;
}

Result<std::unique_ptr<OffscreenTarget>> OffscreenTarget::wrap(GraphicsContext& ctx, rhi::Texture* color, int sampleCount)
{
    if (!color)
        return makeError(ErrorCode::InvalidArgument, "null colour texture");
    if (!(color->flags() & rhi::Texture::RenderTarget))
        return makeError(ErrorCode::InvalidArgument, "colour texture was not created with RenderTarget usage");
    if (color->sampleCount() != 1)
        return makeError(ErrorCode::Unsupported, "multisampled host targets are not supported yet");
    std::unique_ptr<OffscreenTarget> t(new OffscreenTarget);
    t->m_shared = ctx.sharedResources();
    t->m_size = color->pixelSize();
    t->m_colorRaw = color;
    if (auto r = t->createDepthAndTargets(ctx, sampleCount); !r)
        return r.error();
    return t;
}

Result<void> OffscreenTarget::createDepthAndTargets(GraphicsContext& ctx, int sampleCount)
{
    rhi::Device* dev = ctx.rhi();
    const Size size = m_size;
    const auto counts = dev->supportedSampleCounts();
    if (std::find(counts.begin(), counts.end(), sampleCount) == counts.end())
        return makeError(ErrorCode::Unsupported, "the device does not support this MSAA sample count");
    m_samples = sampleCount;
    const bool ms = sampleCount > 1;
    // A depth *texture* (not a transient attachment): multi-pass graphs need depth to survive between passes.
    m_depth = adopt(dev->newTexture(rhi::Texture::D32F, size, sampleCount, rhi::Texture::RenderTarget));
    if (!m_depth->create())
        return makeError(ErrorCode::ResourceCreationFailed, "offscreen depth buffer creation failed");

    // Multisampled: passes draw into a multisampled texture that survives between passes; a final
    // empty pass resolves it into the single-sampled colour image.
    rhi::Texture* drawColor = m_colorRaw;
    if (ms) {
        m_msColor = adopt(dev->newTexture(m_colorRaw->format(), size, sampleCount, rhi::Texture::RenderTarget));
        if (!m_msColor->create())
            return makeError(ErrorCode::ResourceCreationFailed, "multisampled colour texture creation failed");
        drawColor = m_msColor.get();
    }
    rhi::TextureRenderTargetDescription desc{rhi::ColorAttachment(drawColor)};
    desc.setDepthTexture(m_depth.get());

    m_clearRt = adopt(dev->newTextureRenderTarget(desc));
    m_rpDesc = adopt(m_clearRt->newCompatibleRenderPassDescriptor());
    m_clearRt->setRenderPassDescriptor(m_rpDesc.get());
    if (!m_rpDesc || !m_clearRt->create())
        return makeError(ErrorCode::ResourceCreationFailed, "offscreen render target creation failed");

    m_loadRt = adopt(dev->newTextureRenderTarget(
        desc, rhi::TextureRenderTarget::PreserveColorContents | rhi::TextureRenderTarget::PreserveDepthStencilContents));
    m_loadRpDesc = adopt(m_loadRt->newCompatibleRenderPassDescriptor());
    m_loadRt->setRenderPassDescriptor(m_loadRpDesc.get());
    if (!m_loadRpDesc || !m_loadRt->create())
        return makeError(ErrorCode::ResourceCreationFailed, "offscreen (load) render target creation failed");

    if (ms) {
        rhi::ColorAttachment att(m_msColor.get());
        att.setResolveTexture(m_colorRaw);
        rhi::TextureRenderTargetDescription rdesc{att};
        rdesc.setDepthTexture(m_depth.get());
        m_resolveRt = adopt(dev->newTextureRenderTarget(
            rdesc, rhi::TextureRenderTarget::PreserveColorContents | rhi::TextureRenderTarget::PreserveDepthStencilContents));
        m_resolveRpDesc = adopt(m_resolveRt->newCompatibleRenderPassDescriptor());
        m_resolveRt->setRenderPassDescriptor(m_resolveRpDesc.get());
        if (!m_resolveRpDesc || !m_resolveRt->create())
            return makeError(ErrorCode::ResourceCreationFailed, "MSAA resolve render target creation failed");
    }

    m_bytes = static_cast<std::int64_t>(size.width()) * size.height() * 4 * ((m_color ? 2 : 1) + (ms ? sampleCount : 0)); // estimate
    ctx.trackAllocation(m_bytes);
    return {};
}

OffscreenTarget::~OffscreenTarget()
{
    if (auto shared = m_shared.lock())
        shared->trackAllocation(-m_bytes);
}

void enqueueTextureReadback(rhi::ResourceUpdateBatch* batch, rhi::Texture* texture, std::function<void(Image)> done)
{
    auto* result = new rhi::ReadbackResult; // freed in the completion callback
    const bool bgra = texture->format() == rhi::Texture::BGRA8;
    result->completed = [result, done = std::move(done), bgra] {
        Image img;
        img.format = bgra ? Image::Format::BGRA8 : Image::Format::RGBA8;
        img.width = result->pixelSize.width();
        img.height = result->pixelSize.height();
        img.data = std::move(result->data);
        delete result;
        done(std::move(img));
    };
    batch->readBackTexture(rhi::ReadbackDescription(texture), result);
}

void OffscreenTarget::enqueueReadback(rhi::ResourceUpdateBatch* batch, std::function<void(Image)> done)
{
    enqueueTextureReadback(batch, m_colorRaw, std::move(done));
}

} // namespace mvx
