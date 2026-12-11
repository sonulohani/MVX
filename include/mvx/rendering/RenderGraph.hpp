// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <mvx/core/Result.hpp>
#include <mvx/rendering/Export.hpp>
#include <mvx/rendering/Types.hpp>

namespace mvx {

class RenderPassContext; // execution-time services (QRhi), see RenderPassContext.hpp
class RenderGraph;
class RenderGraphBuilder;

/// Typed handle to a graph resource. Created by the RenderGraph *before* the
/// passes that use it and handed to them (constructor arguments).
struct ResourceId {
    static constexpr std::uint32_t kInvalid = 0xFFFFFFFFu;
    std::uint32_t value = kInvalid;
    [[nodiscard]] constexpr bool isValid() const noexcept { return value != kInvalid; }
    friend constexpr bool operator==(ResourceId, ResourceId) = default;
};

struct PassId {
    static constexpr std::uint32_t kInvalid = 0xFFFFFFFFu;
    std::uint32_t value = kInvalid;
    [[nodiscard]] constexpr bool isValid() const noexcept { return value != kInvalid; }
    friend constexpr bool operator==(PassId, PassId) = default;
};

enum class ResourceKind {
    Imported,   ///< supplied by the caller each frame (view colour/depth, history buffers, ...)
    Transient,  ///< produced and consumed inside one frame; described by TextureDesc
};

enum class PixelFormat { RGBA8, BGRA8, R8, R16F, RGBA16F, RGBA32F, R32UI, D24S8, D32F };

/// Description of a transient texture. width/height == 0 means "view size".
struct TextureDesc {
    PixelFormat format = PixelFormat::RGBA8;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    friend constexpr bool operator==(const TextureDesc&, const TextureDesc&) = default;
};

/// A node of the graph: one unit of GPU work (graphics or compute).
class IRenderPass {
public:
    virtual ~IRenderPass() = default;
    [[nodiscard]] virtual std::string_view name() const = 0;
    /// Declares resource accesses. Called on every compile().
    virtual void setup(RenderGraphBuilder& builder) = 0;
    /// Records GPU commands. Only called for enabled passes.
    virtual void execute(RenderPassContext& context) = 0;
    /// Conditional/optional passes: return false to skip for this frame.
    [[nodiscard]] virtual bool isEnabled(const FrameInfo&) const { return true; }
};

/// Used inside IRenderPass::setup().
class MVX_RENDERING_EXPORT RenderGraphBuilder {
public:
    /// Reads the resource as produced this frame (runs after every writer).
    void read(ResourceId id);
    /// Reads the contents from *before* this frame's writers (e.g. history).
    void readPrevious(ResourceId id);
    /// Writes (overwrites or accumulates). Writers of one resource run in registration order.
    void write(ResourceId id);
    /// Modifies in place; ordered among the writers by registration order.
    void readWrite(ResourceId id);
    /// Explicit ordering constraint when resources alone do not express it.
    void after(PassId other);

private:
    friend class RenderGraph;
    struct Access {
        std::vector<ResourceId> reads, readsPrevious, writes;
        std::vector<PassId> after;
    };
    Access m_access;
};

struct ResourceLifetime {
    ResourceId resource;
    int firstUse = -1;  ///< index into CompiledRenderGraph::order(), -1 = unused
    int lastUse = -1;
};

/// The result of compile(): an execution order plus diagnostics. Independent of
/// the RenderGraph that produced it (it shares ownership of the pass objects).
class MVX_RENDERING_EXPORT CompiledRenderGraph {
public:
    struct Edge {
        PassId from, to;
        std::string reason;
    };

    [[nodiscard]] const std::vector<PassId>& order() const noexcept { return m_order; }
    [[nodiscard]] const std::vector<Edge>& edges() const noexcept { return m_edges; }
    [[nodiscard]] const std::vector<ResourceLifetime>& lifetimes() const noexcept { return m_lifetimes; }
    [[nodiscard]] const std::vector<std::string>& warnings() const noexcept { return m_warnings; }
    [[nodiscard]] IRenderPass* pass(PassId id) const { return m_passes[id.value].get(); }
    [[nodiscard]] std::string_view passName(PassId id) const { return m_passes[id.value]->name(); }
    [[nodiscard]] std::string_view resourceName(ResourceId id) const { return m_resourceNames[id.value]; }
    [[nodiscard]] ResourceKind resourceKind(ResourceId id) const { return m_resourceKinds[id.value]; }
    [[nodiscard]] std::size_t resourceCount() const noexcept { return m_resourceNames.size(); }
    [[nodiscard]] ResourceId viewColor() const noexcept { return m_viewColor; }
    [[nodiscard]] ResourceId viewDepth() const noexcept { return m_viewDepth; }
    /// Mermaid flowchart of passes and dependencies, for debugging and docs.
    [[nodiscard]] std::string toMermaid() const;

private:
    friend class RenderGraph;
    std::vector<std::shared_ptr<IRenderPass>> m_passes;
    std::vector<std::string> m_resourceNames;
    std::vector<ResourceKind> m_resourceKinds;
    std::vector<PassId> m_order;
    std::vector<Edge> m_edges;
    std::vector<ResourceLifetime> m_lifetimes;
    std::vector<std::string> m_warnings;
    ResourceId m_viewColor, m_viewDepth;
};

/// Description of a frame's GPU work. Independent of the scene graph.
///
/// Ordering rules (see docs/render_graph.md):
///  * writers of a resource run in registration order,
///  * readers run after all writers of that resource (unless readPrevious),
///  * after()/addOrderConstraint() add explicit edges,
///  * ties are resolved by registration order, so the result is deterministic.
class MVX_RENDERING_EXPORT RenderGraph {
public:
    RenderGraph();

    /// Resources supplied by the caller. The view's colour/depth targets always exist.
    [[nodiscard]] ResourceId viewColor() const noexcept { return m_viewColor; }
    [[nodiscard]] ResourceId viewDepth() const noexcept { return m_viewDepth; }
    ResourceId importTexture(std::string name);
    ResourceId createTexture(std::string name, TextureDesc desc);

    template<class P, class... Args>
    P& addPass(Args&&... args)
    {
        auto pass = std::make_shared<P>(std::forward<Args>(args)...);
        P& ref = *pass;
        addPass(std::move(pass));
        return ref;
    }
    PassId addPass(std::shared_ptr<IRenderPass> pass);
    /// `before` must run before `after`.
    void addOrderConstraint(PassId before, PassId after);

    [[nodiscard]] std::size_t passCount() const noexcept { return m_passes.size(); }
    [[nodiscard]] PassId lastPassId() const noexcept
    {
        return PassId{static_cast<std::uint32_t>(m_passes.size() - 1)};
    }

    /// Resolves dependencies, orders passes, validates resources. CPU only.
    [[nodiscard]] Result<CompiledRenderGraph> compile() const;

private:
    struct ResourceInfo {
        std::string name;
        ResourceKind kind;
        TextureDesc desc;
    };
    std::vector<std::shared_ptr<IRenderPass>> m_passes;
    std::vector<ResourceInfo> m_resources;
    std::vector<std::pair<PassId, PassId>> m_constraints;
    ResourceId m_viewColor, m_viewDepth;
};

} // namespace mvx
