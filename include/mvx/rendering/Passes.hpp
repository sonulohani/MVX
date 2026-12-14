// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <mvx/rendering/RenderPassContext.hpp>

namespace mvx {

/// Clears the view and draws the opaque queue. Built-in pass: it uses only the
/// public IRenderPass interface, exactly like an application pass would.
class MVX_RENDERING_EXPORT OpaquePass final : public IRenderPass {
public:
    OpaquePass(ResourceId color, ResourceId depth) : m_color(color), m_depth(depth) {}
    [[nodiscard]] std::string_view name() const override { return "OpaquePass"; }
    void setup(RenderGraphBuilder& b) override
    {
        b.write(m_color);
        b.write(m_depth);
    }
    void execute(RenderPassContext& ctx) override;

private:
    ResourceId m_color, m_depth;
};

/// Draws the transparent queue (back to front, alpha blended) over the opaque result. Entries of different
/// renderers (meshes, volumes, CSG) interleave by sort key. In TransparencyMode::Sorted it also draws
/// categories::Annotation last. Records the opaque depth copy (OpaqueDepth) before its render pass.
class MVX_RENDERING_EXPORT TransparentPass final : public IRenderPass {
public:
    TransparentPass(ResourceId color, ResourceId depth) : m_color(color), m_depth(depth) {}
    [[nodiscard]] std::string_view name() const override { return "TransparentPass"; }
    void setup(RenderGraphBuilder& b) override
    {
        b.readWrite(m_color);
        b.read(m_depth);
    }
    void execute(RenderPassContext& ctx) override;

private:
    ResourceId m_color, m_depth;
};

/// Opaque followed by transparent geometry. Applications may replace it entirely.
/// Weighted blended OIT, step 1: draws categories::OitTransparent into the
/// accumulation/coverage targets (depth-tested against the opaque depth).
/// Does nothing when OIT is not active.
class MVX_RENDERING_EXPORT OitAccumulatePass final : public IRenderPass {
public:
    explicit OitAccumulatePass(ResourceId depth) : m_depth(depth) {}
    [[nodiscard]] std::string_view name() const override { return "OitAccumulatePass"; }
    void setup(RenderGraphBuilder& b) override { b.read(m_depth); }
    void execute(RenderPassContext& ctx) override;

private:
    ResourceId m_depth;
};

/// Step 2: blends the accumulated transparency over the view colour.
class MVX_RENDERING_EXPORT OitCompositePass final : public IRenderPass {
public:
    OitCompositePass(ResourceId color, ResourceId depth) : m_color(color), m_depth(depth) {}
    [[nodiscard]] std::string_view name() const override { return "OitCompositePass"; }
    void setup(RenderGraphBuilder& b) override
    {
        b.readWrite(m_color);
        b.read(m_depth);
    }
    void execute(RenderPassContext& ctx) override;

private:
    ResourceId m_color, m_depth;
};

/// Depth peeling: renders categories::Peeled once per layer (nearest first) into
/// separate images, then blends the layers over the view colour back to front, drawing the depth-bounded
/// contributors (categories::Slab: volumes, CSG) between the layers they fall between, and finally categories::Annotation.
/// Does nothing when peeling is inactive or nothing was submitted.
class MVX_RENDERING_EXPORT DepthPeelPass final : public IRenderPass {
public:
    DepthPeelPass(ResourceId color, ResourceId depth) : m_color(color), m_depth(depth) {}
    [[nodiscard]] std::string_view name() const override { return "DepthPeelPass"; }
    void setup(RenderGraphBuilder& b) override
    {
        b.readWrite(m_color);
        b.read(m_depth);
    }
    void execute(RenderPassContext& ctx) override;

private:
    ResourceId m_color, m_depth;
};

/// A-buffer, step 1: appends the translucent fragments to the per-pixel lists: categories::ABufferSurface (meshes)
/// in one render pass over the view (colour writes off, depth tested against the opaque depth), then
/// categories::ABufferRanged (volumes, CSG results) in a second one, so contributors see every surface.
/// Records the opaque depth copy first. Does nothing when the A-buffer is not active.
class MVX_RENDERING_EXPORT ABufferCollectPass final : public IRenderPass {
public:
    ABufferCollectPass(ResourceId color, ResourceId depth) : m_color(color), m_depth(depth) {}
    [[nodiscard]] std::string_view name() const override { return "ABufferCollectPass"; }
    void setup(RenderGraphBuilder& b) override
    {
        b.read(m_depth);
        b.readWrite(m_color);   // drawn into the view's pass (colour writes off): keeps it ordered with the others
    }
    void execute(RenderPassContext& ctx) override;

private:
    ResourceId m_color, m_depth;
};

/// Step 2: sorts every pixel's fragments, composites them over the view colour and empties the lists, then draws
/// categories::Annotation.
class MVX_RENDERING_EXPORT ABufferResolvePass final : public IRenderPass {
public:
    ABufferResolvePass(ResourceId color, ResourceId depth) : m_color(color), m_depth(depth) {}
    [[nodiscard]] std::string_view name() const override { return "ABufferResolvePass"; }
    void setup(RenderGraphBuilder& b) override
    {
        b.readWrite(m_color);
        b.read(m_depth);
    }
    void execute(RenderPassContext& ctx) override;

private:
    ResourceId m_color, m_depth;
};

/// Appends the translucent stage of `mode` (Sorted: TransparentPass; WeightedBlended: TransparentPass, OIT accumulate
/// and composite; DepthPeeling: TransparentPass, DepthPeelPass; ABuffer: TransparentPass, A-buffer collect and
/// resolve) to a graph that already has its opaque passes.
MVX_RENDERING_EXPORT void addTranslucentPasses(RenderGraph& graph, TransparencyMode mode);
/// Appends the translucent passes of every mode; each is a no-op unless the engine's effective mode (see
/// FramePrepareContext::transparencyMode()) is its own. For graphs built before the mode is known (makeCsgRenderGraph).
MVX_RENDERING_EXPORT void addTranslucentPassesForAllModes(RenderGraph& graph);

[[nodiscard]] MVX_RENDERING_EXPORT RenderGraph makeDefaultRenderGraph();
/// Opaque, sorted transparent, then DepthPeelPass.
[[nodiscard]] MVX_RENDERING_EXPORT RenderGraph makeDepthPeelingRenderGraph();
/// Opaque, sorted transparent, then weighted blended OIT accumulate + composite.
[[nodiscard]] MVX_RENDERING_EXPORT RenderGraph makeWeightedBlendedRenderGraph();
/// Opaque, sorted transparent, then the A-buffer collect + resolve.
[[nodiscard]] MVX_RENDERING_EXPORT RenderGraph makeABufferRenderGraph();

} // namespace mvx
