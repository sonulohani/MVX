// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>

#include <QSize>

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
    [[nodiscard]] static Result<std::unique_ptr<OitTargets>> create(GraphicsContext& graphics, QSize size,
                                                                    QRhiTexture* depth);
    ~OitTargets();
    OitTargets(const OitTargets&) = delete;
    OitTargets& operator=(const OitTargets&) = delete;

    [[nodiscard]] QSize size() const noexcept { return m_size; }
    [[nodiscard]] QRhiTexture* depth() const noexcept { return m_depthRaw; }
    /// Both colour attachments cleared to 0, depth preserved.
    [[nodiscard]] QRhiTextureRenderTarget* renderTarget() const noexcept { return m_rt.get(); }
    /// Create the transparent-mesh pipelines against this (two colour outputs, blending set by the caller).
    [[nodiscard]] QRhiRenderPassDescriptor* renderPassDescriptor() const noexcept { return m_rpDesc.get(); }

    /// Draws the composite into the render pass active on `cb`; `rp` is that pass's descriptor.
    void composite(QRhiCommandBuffer* cb, QRhiRenderPassDescriptor* rp, QSize viewport = {});

private:
    OitTargets() = default;

    GraphicsContext* m_graphics = nullptr;
    QSize m_size;
    QRhiTexture* m_depthRaw = nullptr;
    RhiPtr<QRhiTexture> m_accum, m_coverage;
    RhiPtr<QRhiRenderPassDescriptor> m_rpDesc;
    RhiPtr<QRhiTextureRenderTarget> m_rt;
    RhiPtr<QRhiSampler> m_sampler;
    RhiPtr<QRhiShaderResourceBindings> m_srb;
    RhiPtr<QRhiGraphicsPipeline> m_pipeline;
    QRhiRenderPassDescriptor* m_pipelineRp = nullptr;
    QShader m_vs, m_fs;
};

} // namespace mvx
