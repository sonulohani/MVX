// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <memory>

#include <mvx/csg/CsgCapacity.hpp>
#include <mvx/csg/CsgModel.hpp>
#include <mvx/rendering/Passes.hpp>
#include <mvx/rendering/Renderer.hpp>

namespace mvx {

/// Overflow counters read back from the GPU (cumulative since the renderer was initialized).
struct CsgOverflowStats {
    std::uint64_t droppedFragments = 0;  ///< crossings that did not fit fragmentsPerPixel (those pixels may be wrong)
    std::uint64_t overflowPixels = 0;    ///< pixel-passes that had more crossings than fragmentsPerPixel
    std::uint64_t truncatedPixels = 0;   ///< pixels with more than 12 result surfaces (the farthest were dropped)
};

/// GPU CSG preview renderer. Needs `csgSceneExtractor()` registered, the graph from `makeCsgRenderGraph()` and a
/// device with fragment stores/atomics. See docs/gpu_csg.md.
///
///   builder.addSceneExtractor(csgSceneExtractor(provider))
///          .addRenderer<CsgRenderer>()
///          .setRenderGraph(makeCsgRenderGraph());
class MVX_CSG_EXPORT CsgRenderer final : public IRenderer {
public:
    static constexpr RendererId kId = RendererId::fromName("mvx.csg");

    CsgRenderer();
    ~CsgRenderer() override;

    [[nodiscard]] RendererTraits traits() const override { return {kId, "CsgRenderer", 20}; }
    void initialize(GraphicsContext& graphics) override;
    void prepare(const RenderScene& scene, FramePrepareContext& context) override;
    void render(RenderContext& context, const RenderQueue& queue) override;
    void releaseResources(GraphicsContext& graphics) override;
    /// Picks the visible CSG result at a pixel (docs/gpu_csg.md, "Picking"); see IRenderer::pick().
    [[nodiscard]] bool pick(const RendererPickRequest& request, RendererPickCallback done) override;
    /// With `maxHits > 1` one hit per CSG base under the pixel (the visible surface of its result);
    /// PickTransparency::SkipTranslucent leaves translucent bases out. docs/picking_system.md.
    [[nodiscard]] bool pickHits(const RendererPickRequest& request, RendererPickHitsCallback done) override;
    [[nodiscard]] PickTargets pickTargets() const override { return PickTargets::Csg; }
    [[nodiscard]] std::uint64_t pickMemoryBytes() const override;

    /// Called by the engine after the frame's passes (outside a render pass): schedules the counter readback.
    void finishFrame(rhi::CommandBuffer* commandBuffer) override;

    /// True when the last prepare() queued CSG work.
    [[nodiscard]] bool active() const noexcept;
    /// Storage plan used by the last prepare().
    [[nodiscard]] CsgCapacity capacity() const noexcept;
    [[nodiscard]] CsgOverflowStats overflow() const noexcept;
    /// Bytes of GPU memory held for fragment storage (0 after releaseResources()).
    [[nodiscard]] std::uint64_t storageBytes() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

/// Collects the fragments of all CSG operands (after the opaque pass, depth-tested against it).
class MVX_CSG_EXPORT CsgCollectPass final : public IRenderPass {
public:
    CsgCollectPass(ResourceId color, ResourceId depth) : m_color(color), m_depth(depth) {}
    [[nodiscard]] std::string_view name() const override { return "CsgCollectPass"; }
    void setup(RenderGraphBuilder& b) override
    {
        b.readWrite(m_color);
        b.readWrite(m_depth);  // ordered between the opaque and the resolve pass, which both write depth
    }
    void execute(RenderPassContext& ctx) override;

private:
    ResourceId m_color, m_depth;
};

/// Resolves the collected fragments with a full-screen draw. `translucent == false` draws the pixels whose stack
/// ends in an opaque surface (depth writes). `translucent == true` does nothing since unified transparency: the
/// translucent stacks are drawn by the engine's translucent passes (sorted queue, OIT or depth-peeling slabs) through
/// FramePrepareContext::submitTranslucent(); the class stays so existing graphs keep compiling.
class MVX_CSG_EXPORT CsgResolvePass final : public IRenderPass {
public:
    CsgResolvePass(ResourceId color, ResourceId depth, bool translucent)
        : m_color(color), m_depth(depth), m_translucent(translucent)
    {
    }
    [[nodiscard]] std::string_view name() const override { return m_translucent ? "CsgResolveTranslucentPass" : "CsgResolveOpaquePass"; }
    void setup(RenderGraphBuilder& b) override
    {
        b.readWrite(m_color);
        if (m_translucent)
            b.read(m_depth);
        else
            b.readWrite(m_depth);
    }
    void execute(RenderPassContext& ctx) override;

private:
    ResourceId m_color, m_depth;
    bool m_translucent;
};

/// Opaque meshes, CSG collect + opaque resolve, then the translucent passes of every transparency mode (each is a
/// no-op unless EngineConfig::rendering.transparency selects it): CSG results interleave with ordinary translucent
/// meshes and volumes. See docs/unified_transparency.md.
[[nodiscard]] MVX_CSG_EXPORT RenderGraph makeCsgRenderGraph();

} // namespace mvx
