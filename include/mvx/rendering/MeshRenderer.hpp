// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <memory>

#include <mvx/rendering/Renderer.hpp>

namespace mvx {

/// Built-in renderer for MeshItems: Blinn-Phong shading, optional wireframe,
/// back-face culling, per-draw dynamic uniforms, pipeline cache, opaque and
/// alpha-blended draws. Draws mesh items whose renderer override is unset or
/// equals MeshRenderer::kId.
class MVX_RENDERING_EXPORT MeshRenderer final : public IRenderer {
public:
    static constexpr RendererId kId = RendererId::fromName("mvx.mesh");

    MeshRenderer();
    ~MeshRenderer() override;

    [[nodiscard]] RendererTraits traits() const override { return {kId, "MeshRenderer", 0}; }
    void initialize(GraphicsContext& graphics) override;
    void prepare(const RenderScene& scene, FramePrepareContext& context) override;
    void render(RenderContext& context, const RenderQueue& queue) override;
    void releaseResources(GraphicsContext& graphics) override;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace mvx
