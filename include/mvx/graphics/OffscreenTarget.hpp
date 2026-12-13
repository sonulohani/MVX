// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <functional>
#include <memory>

#include <mvx/core/Geometry2D.hpp>
#include <mvx/core/Image.hpp>
#include <mvx/core/Result.hpp>
#include <mvx/graphics/Export.hpp>
#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/SharedGpuResources.hpp>

namespace mvx {

class GraphicsContext;

/// Queues an asynchronous readback of a colour texture (RGBA8/BGRA8) into `batch`. `done` is
/// invoked when the frame that executes the batch completes (for offscreen frames: inside
/// endOffscreenFrame), on the calling thread.
MVX_GRAPHICS_EXPORT void enqueueTextureReadback(rhi::ResourceUpdateBatch* batch, rhi::Texture* texture,
                                                std::function<void(Image)> done);

/// Colour + depth/stencil offscreen render target with two compatible render targets: one that
/// clears at pass begin and one that preserves contents. Owned resources; the colour texture can
/// be sampled and read back.
class MVX_GRAPHICS_EXPORT OffscreenTarget {
public:
    [[nodiscard]] static Result<std::unique_ptr<OffscreenTarget>>
    create(GraphicsContext& context, Size size, rhi::Texture::Format colorFormat = rhi::Texture::RGBA8, int sampleCount = 1);

    /// Renders into a colour texture owned by someone else (for example the image of a host
    /// framework, wrapped with rhi::Texture::createFrom). Only depth and the render targets are
    /// owned. The texture must have been created with `rhi::Texture::RenderTarget`, must outlive
    /// this object, and must not be recreated while it is in use.
    ///
    /// `sampleCount > 1` renders into multisampled attachments owned here and resolves into
    /// `color`; `color` itself stays single-sampled.
    [[nodiscard]] static Result<std::unique_ptr<OffscreenTarget>> wrap(GraphicsContext& context, rhi::Texture* color,
                                                                       int sampleCount = 1);

    ~OffscreenTarget();
    OffscreenTarget(const OffscreenTarget&) = delete;
    OffscreenTarget& operator=(const OffscreenTarget&) = delete;

    [[nodiscard]] Size size() const noexcept { return m_size; }
    /// The single-sampled colour image (the resolve destination when multisampled).
    [[nodiscard]] rhi::Texture* colorTexture() const noexcept { return m_colorRaw; }
    [[nodiscard]] int sampleCount() const noexcept { return m_samples; }
    [[nodiscard]] rhi::Texture* depthStencil() const noexcept { return m_depth.get(); }
    /// Render target whose passes clear (use for the first pass).
    [[nodiscard]] rhi::TextureRenderTarget* clearTarget() const noexcept { return m_clearRt.get(); }
    /// Render target whose passes preserve colour and depth (later passes).
    [[nodiscard]] rhi::TextureRenderTarget* loadTarget() const noexcept { return m_loadRt.get(); }
    /// Multisampled targets only (nullptr otherwise): preserves the multisampled colour and resolves
    /// it into colorTexture() when its pass ends. The engine runs an empty pass on it after the render graph.
    [[nodiscard]] rhi::TextureRenderTarget* resolveTarget() const noexcept { return m_resolveRt.get(); }
    /// Render pass descriptor valid for pipelines used with either target.
    [[nodiscard]] rhi::RenderPassDescriptor* renderPassDescriptor() const noexcept { return m_rpDesc.get(); }

    /// Queues a colour readback into `batch`. `done` is invoked from inside the frame-completion
    /// path (for offscreen frames: during endOffscreenFrame).
    void enqueueReadback(rhi::ResourceUpdateBatch* batch, std::function<void(Image)> done);

private:
    OffscreenTarget() = default;
    [[nodiscard]] Result<void> createDepthAndTargets(GraphicsContext& context, int sampleCount);

    std::weak_ptr<SharedGpuResources> m_shared;   // accounting only: the target must not keep the device alive
    Size m_size;
    RhiPtr<rhi::Texture> m_color;   // empty when the colour texture is external
    rhi::Texture* m_colorRaw = nullptr;
    RhiPtr<rhi::Texture> m_msColor;  // multisampled colour (sampleCount > 1)
    RhiPtr<rhi::Texture> m_depth;
    int m_samples = 1;
    RhiPtr<rhi::RenderPassDescriptor> m_rpDesc;
    RhiPtr<rhi::RenderPassDescriptor> m_loadRpDesc;
    RhiPtr<rhi::TextureRenderTarget> m_clearRt;
    RhiPtr<rhi::TextureRenderTarget> m_loadRt;
    RhiPtr<rhi::TextureRenderTarget> m_resolveRt;
    RhiPtr<rhi::RenderPassDescriptor> m_resolveRpDesc;
    std::int64_t m_bytes = 0;
};

} // namespace mvx
