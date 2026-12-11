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

/// Draws the transparent queue (back to front, alpha blended) over the opaque result.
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
/// separate images, then blends the layers over the view colour back to front.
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

[[nodiscard]] MVX_RENDERING_EXPORT RenderGraph makeDefaultRenderGraph();
/// Opaque, sorted transparent, then DepthPeelPass.
[[nodiscard]] MVX_RENDERING_EXPORT RenderGraph makeDepthPeelingRenderGraph();
/// Opaque, sorted transparent, then weighted blended OIT accumulate + composite.
[[nodiscard]] MVX_RENDERING_EXPORT RenderGraph makeWeightedBlendedRenderGraph();

} // namespace mvx
