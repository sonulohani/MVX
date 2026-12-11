// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <functional>

#include <QImage>
#include <QSize>

#include <mvx/core/Result.hpp>
#include <mvx/graphics/Export.hpp>
#include <mvx/graphics/GpuResources.hpp>

namespace mvx {

class GraphicsContext;

/// Queues an asynchronous readback of a colour texture (RGBA8/BGRA8) into
/// `batch`. `done` is invoked when the frame that executes the batch completes
/// (for offscreen frames: inside endOffscreenFrame), on the calling thread.
MVX_GRAPHICS_EXPORT void enqueueTextureReadback(QRhiResourceUpdateBatch* batch, QRhiTexture* texture,
                                                std::function<void(QImage)> done);

/// Colour + depth/stencil offscreen render target with two compatible render
/// targets: one that clears at pass begin and one that preserves contents.
/// Owned resources; the colour texture can be sampled and read back.
class MVX_GRAPHICS_EXPORT OffscreenTarget {
public:
    [[nodiscard]] static Result<std::unique_ptr<OffscreenTarget>>
    create(GraphicsContext& context, QSize size,
           QRhiTexture::Format colorFormat = QRhiTexture::RGBA8);

    /// Renders into a colour texture owned by someone else (for example a
    /// `QQuickRhiItem`'s texture). Only depth and the render targets are owned.
    /// The texture must have been created with `QRhiTexture::RenderTarget`, must
    /// outlive this object, and must not be recreated while it is in use.
    [[nodiscard]] static Result<std::unique_ptr<OffscreenTarget>> wrap(GraphicsContext& context, QRhiTexture* color);

    ~OffscreenTarget();
    OffscreenTarget(const OffscreenTarget&) = delete;
    OffscreenTarget& operator=(const OffscreenTarget&) = delete;

    [[nodiscard]] QSize size() const noexcept { return m_size; }
    [[nodiscard]] QRhiTexture* colorTexture() const noexcept { return m_colorRaw; }
    [[nodiscard]] QRhiTexture* depthStencil() const noexcept { return m_depth.get(); }
    /// Render target whose passes clear (use for the first pass).
    [[nodiscard]] QRhiTextureRenderTarget* clearTarget() const noexcept { return m_clearRt.get(); }
    /// Render target whose passes preserve colour and depth (later passes).
    [[nodiscard]] QRhiTextureRenderTarget* loadTarget() const noexcept { return m_loadRt.get(); }
    /// Render pass descriptor valid for pipelines used with either target.
    [[nodiscard]] QRhiRenderPassDescriptor* renderPassDescriptor() const noexcept { return m_rpDesc.get(); }

    /// Queues a colour readback into `batch`. `done` is invoked from inside the
    /// frame-completion path (for offscreen frames: during endOffscreenFrame).
    void enqueueReadback(QRhiResourceUpdateBatch* batch, std::function<void(QImage)> done);

private:
    OffscreenTarget() = default;
    [[nodiscard]] Result<void> createDepthAndTargets(GraphicsContext& context);

    GraphicsContext* m_context = nullptr;
    QSize m_size;
    RhiPtr<QRhiTexture> m_color;   // empty when the colour texture is external
    QRhiTexture* m_colorRaw = nullptr;
    RhiPtr<QRhiTexture> m_depth;
    RhiPtr<QRhiRenderPassDescriptor> m_rpDesc;
    RhiPtr<QRhiRenderPassDescriptor> m_loadRpDesc;
    RhiPtr<QRhiTextureRenderTarget> m_clearRt;
    RhiPtr<QRhiTextureRenderTarget> m_loadRt;
    std::int64_t m_bytes = 0;
};

} // namespace mvx
