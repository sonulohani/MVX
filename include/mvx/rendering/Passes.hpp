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
[[nodiscard]] MVX_RENDERING_EXPORT RenderGraph makeDefaultRenderGraph();

} // namespace mvx
