// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>
#include <vector>

#include <QSize>

#include <mvx/core/Result.hpp>
#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/rendering/Export.hpp>

namespace mvx {

/// GPU state for depth peeling: `layers` colour images (premultiplied RGBA8), two
/// ping-pong depth textures, and the composite that blends the layers back to front.
///
/// Layer i is rendered into colourImage(i) with depth in depthTexture(i % 2). The
/// fragment shader of layer i (i > 0) rejects fragments not behind
/// depthTexture((i - 1) % 2), and always those not in front of the view's opaque
/// depth (`opaqueDepth()`), so each layer holds the next-nearest translucent surface.
class MVX_RENDERING_EXPORT PeelTargets {
public:
    static constexpr int kMaxLayers = 8;

    /// `opaqueDepth`: the view's single-sampled depth texture (D32F), same size.
    [[nodiscard]] static Result<std::unique_ptr<PeelTargets>> create(GraphicsContext& graphics, QSize size,
                                                                     QRhiTexture* opaqueDepth, int layers);
    ~PeelTargets();
    PeelTargets(const PeelTargets&) = delete;
    PeelTargets& operator=(const PeelTargets&) = delete;

    [[nodiscard]] QSize size() const noexcept { return m_size; }
    [[nodiscard]] int layers() const noexcept { return static_cast<int>(m_layers.size()); }
    [[nodiscard]] QRhiTexture* opaqueDepth() const noexcept { return m_opaqueDepth; }
    [[nodiscard]] QRhiTexture* depthTexture(int parity) const noexcept { return m_depth[parity & 1].get(); }
    [[nodiscard]] QRhiTexture* colorImage(int layer) const { return m_layers[static_cast<std::size_t>(layer)].color.get(); }
    [[nodiscard]] QRhiTextureRenderTarget* renderTarget(int layer) const
    {
        return m_layers[static_cast<std::size_t>(layer)].rt.get();
    }
    /// Descriptor of every layer target; create the peeling pipelines against it.
    [[nodiscard]] QRhiRenderPassDescriptor* renderPassDescriptor() const noexcept { return m_rpDesc.get(); }

    /// Blends colourImage(layer) into the pass active on `cb` (descriptor `rp`).
    void composite(QRhiCommandBuffer* cb, QRhiRenderPassDescriptor* rp, int layer);

private:
    PeelTargets() = default;
    struct Layer {
        RhiPtr<QRhiTexture> color;
        RhiPtr<QRhiTextureRenderTarget> rt;
        RhiPtr<QRhiShaderResourceBindings> srb;
    };

    GraphicsContext* m_graphics = nullptr;
    QSize m_size;
    QRhiTexture* m_opaqueDepth = nullptr;
    RhiPtr<QRhiTexture> m_depth[2];
    std::vector<Layer> m_layers;
    RhiPtr<QRhiRenderPassDescriptor> m_rpDesc;
    RhiPtr<QRhiSampler> m_sampler;
    RhiPtr<QRhiGraphicsPipeline> m_pipeline;
    QRhiRenderPassDescriptor* m_pipelineRp = nullptr;
    QShader m_vs, m_fs;
};

} // namespace mvx
