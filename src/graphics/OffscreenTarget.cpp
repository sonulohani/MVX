// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/graphics/OffscreenTarget.hpp>

#include <mvx/graphics/GraphicsContext.hpp>

namespace mvx {

Result<std::unique_ptr<OffscreenTarget>>
OffscreenTarget::create(GraphicsContext& ctx, QSize size, QRhiTexture::Format format)
{
    if (size.isEmpty() || size.width() > ctx.capabilities().maxTextureSize ||
        size.height() > ctx.capabilities().maxTextureSize)
        return makeError(ErrorCode::InvalidArgument, "invalid offscreen target size");
    if (format != QRhiTexture::RGBA8 && format != QRhiTexture::BGRA8)
        return makeError(ErrorCode::Unsupported, "offscreen colour format must be RGBA8 or BGRA8 for now");

    QRhi* rhi = ctx.rhi();
    std::unique_ptr<OffscreenTarget> t(new OffscreenTarget);
    t->m_context = &ctx;
    t->m_size = size;

    t->m_color = adopt(rhi->newTexture(format, size, 1,
                                       QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
    if (!t->m_color->create())
        return makeError(ErrorCode::ResourceCreationFailed, "offscreen colour texture creation failed");
    t->m_colorRaw = t->m_color.get();
    if (auto r = t->createDepthAndTargets(ctx); !r)
        return r.error();
    return t;
}

Result<std::unique_ptr<OffscreenTarget>> OffscreenTarget::wrap(GraphicsContext& ctx, QRhiTexture* color)
{
    if (!color)
        return makeError(ErrorCode::InvalidArgument, "null colour texture");
    if (!(color->flags() & QRhiTexture::RenderTarget))
        return makeError(ErrorCode::InvalidArgument, "colour texture was not created with RenderTarget usage");
    if (color->sampleCount() != 1)
        return makeError(ErrorCode::Unsupported, "multisampled host targets are not supported yet");
    std::unique_ptr<OffscreenTarget> t(new OffscreenTarget);
    t->m_context = &ctx;
    t->m_size = color->pixelSize();
    t->m_colorRaw = color;
    if (auto r = t->createDepthAndTargets(ctx); !r)
        return r.error();
    return t;
}

Result<void> OffscreenTarget::createDepthAndTargets(GraphicsContext& ctx)
{
    QRhi* rhi = ctx.rhi();
    const QSize size = m_size;
    // A depth *texture* (not a renderbuffer): QRhi never stores renderbuffer contents,
    // and multi-pass graphs need depth to survive between passes.
    m_depth = adopt(rhi->newTexture(QRhiTexture::D24S8, size, 1, QRhiTexture::RenderTarget));
    if (!m_depth->create())
        return makeError(ErrorCode::ResourceCreationFailed, "offscreen depth buffer creation failed");

    QRhiTextureRenderTargetDescription desc{QRhiColorAttachment(m_colorRaw)};
    desc.setDepthTexture(m_depth.get());

    m_clearRt = adopt(rhi->newTextureRenderTarget(desc));
    m_rpDesc = adopt(m_clearRt->newCompatibleRenderPassDescriptor());
    m_clearRt->setRenderPassDescriptor(m_rpDesc.get());
    if (!m_clearRt->create())
        return makeError(ErrorCode::ResourceCreationFailed, "offscreen render target creation failed");

    m_loadRt = adopt(rhi->newTextureRenderTarget(
        desc, QRhiTextureRenderTarget::PreserveColorContents | QRhiTextureRenderTarget::PreserveDepthStencilContents));
    m_loadRpDesc = adopt(m_loadRt->newCompatibleRenderPassDescriptor());
    m_loadRt->setRenderPassDescriptor(m_loadRpDesc.get());
    if (!m_loadRt->create())
        return makeError(ErrorCode::ResourceCreationFailed, "offscreen (load) render target creation failed");

    m_bytes = static_cast<std::int64_t>(size.width()) * size.height() * 4 * (m_color ? 2 : 1); // estimate
    ctx.trackAllocation(m_bytes);
    return {};
}

OffscreenTarget::~OffscreenTarget()
{
    if (m_context)
        m_context->trackAllocation(-m_bytes);
}

void enqueueTextureReadback(QRhiResourceUpdateBatch* batch, QRhiTexture* texture,
                            std::function<void(QImage)> done)
{
    auto* result = new QRhiReadbackResult; // freed in the completion callback
    const bool bgra = texture->format() == QRhiTexture::BGRA8;
    result->completed = [result, done = std::move(done), bgra] {
        const QImage::Format fmt = bgra ? QImage::Format_ARGB32 : QImage::Format_RGBA8888;
        QImage img(reinterpret_cast<const uchar*>(result->data.constData()), result->pixelSize.width(),
                   result->pixelSize.height(), fmt);
        QImage copy = img.copy(); // detach from the readback buffer
        delete result;
        done(std::move(copy));
    };
    batch->readBackTexture(QRhiReadbackDescription(texture), result);
}

void OffscreenTarget::enqueueReadback(QRhiResourceUpdateBatch* batch, std::function<void(QImage)> done)
{
    enqueueTextureReadback(batch, m_color.get(), std::move(done));
}

} // namespace mvx
