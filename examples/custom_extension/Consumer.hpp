// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// A "consuming application's" extension code. Nothing in MVX knows about these
// types: they only use MVX's public interfaces. Shared by the example program
// and by the integration tests so both exercise the same extension.

#pragma once

#include <mvx/engine/EngineBuilder.hpp>
#include <mvx/rendering/Passes.hpp>

namespace consumer {

/// Application data attached to entities (like the brief's SurgicalInstrumentComponent).
struct LandmarkComponent {
    float radius = 3.0f;                 ///< world units (mm)
    mvx::Vec4f color{1, 1, 0, 1};
};

/// What the renderer needs; produced by the extractor on the scene thread.
struct LandmarkItem {
    mvx::Entity entity;
    mvx::Vec3f position;
    float radius = 0;
    mvx::Vec4f color;
};

/// Draws LandmarkItems as camera-facing squares in the Overlay queue.
class LandmarkRenderer final : public mvx::IRenderer {
public:
    LandmarkRenderer();
    ~LandmarkRenderer() override;
    [[nodiscard]] mvx::RendererTraits traits() const override
    {
        return {mvx::RendererId::fromName("app.landmark"), "LandmarkRenderer", 10};
    }
    void initialize(mvx::GraphicsContext& graphics) override;
    void prepare(const mvx::RenderScene& scene, mvx::FramePrepareContext& context) override;
    void render(mvx::RenderContext& context, const mvx::RenderQueue& queue) override;
    void releaseResources(mvx::GraphicsContext& graphics) override;
    /// The renderer's own GPU picking (docs/picking_system.md, "Custom renderers"): one hit per landmark under
    /// the pixel, with a CustomPickDetail whose element is the landmark's index and data its radius.
    [[nodiscard]] bool pickHits(const mvx::RendererPickRequest& request, mvx::RendererPickHitsCallback done) override;
    [[nodiscard]] std::uint64_t pickMemoryBytes() const override;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

/// Application render pass: draws the Overlay queue over the scene.
class OverlayPass final : public mvx::IRenderPass {
public:
    OverlayPass(mvx::ResourceId color, mvx::ResourceId depth) : m_color(color), m_depth(depth) {}
    [[nodiscard]] std::string_view name() const override { return "app.OverlayPass"; }
    void setup(mvx::RenderGraphBuilder& b) override
    {
        b.readWrite(m_color);
        b.read(m_depth);
    }
    void execute(mvx::RenderPassContext& ctx) override
    {
        auto scope = ctx.beginRenderPass(m_color, m_depth, mvx::LoadOp::Load);
        ctx.drawQueue(mvx::categories::Overlay);
    }

private:
    mvx::ResourceId m_color, m_depth;
};

/// Opaque + Transparent + the application's overlay: replaces the default pipeline.
[[nodiscard]] mvx::RenderGraph makeAppRenderGraph();

/// Registers the component's extractor and the renderer on a builder.
inline mvx::EngineBuilder& install(mvx::EngineBuilder& builder)
{
    return builder
        .addExtractor<LandmarkComponent, LandmarkItem>(
            [](const mvx::ExtractContext& ctx, const LandmarkComponent& c) {
                return LandmarkItem{ctx.entity, mvx::toFloat(mvx::transformPoint(ctx.world, {0, 0, 0})), c.radius,
                                    c.color};
            })
        .addRenderer<LandmarkRenderer>()
        .setRenderGraph(makeAppRenderGraph());
}

} // namespace consumer
