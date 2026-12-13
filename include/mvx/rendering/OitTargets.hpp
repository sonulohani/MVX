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

/// GPU state for weighted blended order-independent transparency (McGuire &
/// Bavoil): an accumulation target (RGBA16F) and a coverage target (R16F) that
/// share the view's depth texture (tested, never written), plus the composite
/// that resolves both onto the view colour.
class MVX_RENDERING_EXPORT OitTargets {
public:
    /// `depth` is the view's depth texture; its size must equal `size`.
    [[nodiscard]] static Result<std::unique_ptr<OitTargets>> create(GraphicsContext& graphics, Size size,
                                                                    rhi::Texture* depth);
    ~OitTargets();
    OitTargets(const OitTargets&) = delete;
    OitTargets& operator=(const OitTargets&) = delete;

    [[nodiscard]] Size size() const noexcept { return m_size; }
    [[nodiscard]] rhi::Texture* depth() const noexcept { return m_depthRaw; }
    /// Both colour attachments cleared to 0, depth preserved.
    [[nodiscard]] rhi::TextureRenderTarget* renderTarget() const noexcept { return m_rt.get(); }
    /// Create the transparent-mesh pipelines against this (two colour outputs, blending set by the caller).
    [[nodiscard]] rhi::RenderPassDescriptor* renderPassDescriptor() const noexcept { return m_rpDesc.get(); }

    /// Draws the composite into the render pass active on `cb`; `rp` is that pass's descriptor.
    void composite(rhi::CommandBuffer* cb, rhi::RenderPassDescriptor* rp, Size viewport = {});

private:
    OitTargets() = default;

    GraphicsContext* m_graphics = nullptr;
    Size m_size;
    rhi::Texture* m_depthRaw = nullptr;
    RhiPtr<rhi::Texture> m_accum, m_coverage;
    RhiPtr<rhi::RenderPassDescriptor> m_rpDesc;
    RhiPtr<rhi::TextureRenderTarget> m_rt;
    RhiPtr<rhi::Sampler> m_sampler;
    RhiPtr<rhi::ShaderResourceBindings> m_srb;
    RhiPtr<rhi::GraphicsPipeline> m_pipeline;
    rhi::RenderPassDescriptor* m_pipelineRp = nullptr;
    rhi::Shader m_vs, m_fs;
};

} // namespace mvx
