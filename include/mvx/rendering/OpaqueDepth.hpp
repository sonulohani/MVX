// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>

#include <mvx/core/Geometry2D.hpp>

#include <mvx/core/Result.hpp>
#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/rendering/Export.hpp>

namespace mvx {

/// A sampleable, single-sampled copy of the opaque scene depth (R32F, the raw depth-buffer value in the red channel).
///
/// The view's depth attachment cannot be sampled while a pass renders into it, and it may be multisampled. After the
/// opaque stage (opaque meshes and CSG's opaque resolve) `OpaqueDepthPass` copies it here with one full-screen draw
/// (for MSAA the nearest of the samples is kept), so the translucent stage can read it: volume ray marchers stop at
/// it, CSG and other depth-bounded contributors clip against it (docs/unified_transparency.md).
///
/// Engine-owned; created on demand by the first renderer that asks for it through
/// `FramePrepareContext::opaqueDepthTexture()`, so frames without such a renderer pay nothing.
class MVX_RENDERING_EXPORT OpaqueDepth {
public:
    explicit OpaqueDepth(GraphicsContext& graphics);
    ~OpaqueDepth();
    OpaqueDepth(const OpaqueDepth&) = delete;
    OpaqueDepth& operator=(const OpaqueDepth&) = delete;

    /// Marks the copy as needed this frame and (re)creates it for a view of `size` whose depth texture is `depth`
    /// (`samples` MSAA samples). nullptr when `depth` is null or the device cannot render to R32F.
    [[nodiscard]] rhi::Texture* request(Size size, rhi::Texture* depth, int samples);
    /// A 1x1 R32F texture holding 1.0 ("nothing in front"): for renderers whose view exposes no depth texture.
    [[nodiscard]] rhi::Texture* fallback();
    [[nodiscard]] bool requested() const noexcept { return m_requested; }
    /// The latest copy (nullptr until requested).
    [[nodiscard]] rhi::Texture* texture() const noexcept { return m_texture.get(); }

    void beginFrame() noexcept { m_requested = false; }
    /// Records the copy; call outside a render pass. Does nothing unless requested this frame.
    void record(rhi::CommandBuffer* cb);
    void release();

private:
    void releaseCopy();
    GraphicsContext& m_graphics;
    Size m_size;
    int m_samples = 1;
    rhi::Texture* m_source = nullptr;
    bool m_requested = false;
    bool m_failed = false;
    RhiPtr<rhi::Texture> m_texture, m_fallback;
    RhiPtr<rhi::TextureRenderTarget> m_fallbackRt;
    RhiPtr<rhi::RenderPassDescriptor> m_fallbackRp;
    bool m_fallbackCleared = false;
    RhiPtr<rhi::RenderPassDescriptor> m_rpDesc;
    RhiPtr<rhi::TextureRenderTarget> m_rt;
    RhiPtr<rhi::Sampler> m_sampler;
    RhiPtr<rhi::ShaderResourceBindings> m_srb;
    RhiPtr<rhi::GraphicsPipeline> m_pipeline;
};

} // namespace mvx
