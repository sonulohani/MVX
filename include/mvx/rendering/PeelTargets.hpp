// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>
#include <vector>

#include <mvx/core/Geometry2D.hpp>

#include <mvx/core/Result.hpp>
#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/rendering/Export.hpp>

namespace mvx {

/// GPU state for depth peeling: `layers` colour images (premultiplied RGBA8), one depth texture per layer, and the
/// composite that blends the layers back to front.
///
/// Layer i is rendered into colourImage(i) with depth in depthTexture(i). The fragment shader of layer i (i > 0)
/// rejects fragments not behind depthTexture(i - 1), and always those not in front of the view's opaque depth
/// (`opaqueDepth()`), so each layer holds the next-nearest translucent surface. All layer depths stay valid until
/// the next frame, so depth-bounded contributors (volumes, CSG) can be integrated between two layers
/// (docs/unified_transparency.md); pixels without a surface in layer i hold depth 1.
class MVX_RENDERING_EXPORT PeelTargets {
public:
    static constexpr int kMaxLayers = 8;

    /// `opaqueDepth`: the view's single-sampled depth texture (D32F), same size.
    [[nodiscard]] static Result<std::unique_ptr<PeelTargets>> create(GraphicsContext& graphics, Size size,
                                                                     rhi::Texture* opaqueDepth, int layers);
    ~PeelTargets();
    PeelTargets(const PeelTargets&) = delete;
    PeelTargets& operator=(const PeelTargets&) = delete;

    [[nodiscard]] Size size() const noexcept { return m_size; }
    [[nodiscard]] int layers() const noexcept { return static_cast<int>(m_layers.size()); }
    [[nodiscard]] rhi::Texture* opaqueDepth() const noexcept { return m_opaqueDepth; }
    [[nodiscard]] rhi::Texture* depthTexture(int layer) const { return m_depth[static_cast<std::size_t>(layer)].get(); }
    [[nodiscard]] rhi::Texture* colorImage(int layer) const { return m_layers[static_cast<std::size_t>(layer)].color.get(); }
    [[nodiscard]] rhi::TextureRenderTarget* renderTarget(int layer) const
    {
        return m_layers[static_cast<std::size_t>(layer)].rt.get();
    }
    /// Descriptor of every layer target; create the peeling pipelines against it.
    [[nodiscard]] rhi::RenderPassDescriptor* renderPassDescriptor() const noexcept { return m_rpDesc.get(); }

    /// Blends colourImage(layer) into the pass active on `cb` (descriptor `rp`).
    void composite(rhi::CommandBuffer* cb, rhi::RenderPassDescriptor* rp, int layer);

private:
    PeelTargets() = default;
    struct Layer {
        RhiPtr<rhi::Texture> color;
        RhiPtr<rhi::TextureRenderTarget> rt;
        RhiPtr<rhi::ShaderResourceBindings> srb;
    };

    GraphicsContext* m_graphics = nullptr;
    Size m_size;
    rhi::Texture* m_opaqueDepth = nullptr;
    std::vector<RhiPtr<rhi::Texture>> m_depth;
    std::vector<Layer> m_layers;
    RhiPtr<rhi::RenderPassDescriptor> m_rpDesc;
    RhiPtr<rhi::Sampler> m_sampler;
    RhiPtr<rhi::GraphicsPipeline> m_pipeline;
    rhi::RenderPassDescriptor* m_pipelineRp = nullptr;
    rhi::Shader m_vs, m_fs;
};

} // namespace mvx
