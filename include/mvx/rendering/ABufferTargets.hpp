// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <mvx/core/Geometry2D.hpp>

#include <mvx/core/Result.hpp>
#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/rendering/Export.hpp>

namespace mvx {

/// What the A-buffer did in the most recent frame whose statistics came back from the GPU (they arrive one or
/// more frames late) plus running totals.
struct ABufferStats {
    std::uint32_t capacity = 0;          ///< nodes in the pool (view pixels x RenderConfig::aBufferNodesPerPixel)
    std::uint32_t fragments = 0;         ///< fragments appended in that frame, dropped ones included
    std::uint32_t droppedFragments = 0;  ///< fragments of that frame that did not fit the pool (not drawn)
    std::uint32_t truncatedPixels = 0;   ///< pixels of that frame with more fragments than the resolve sorts
    std::uint64_t overflowFrames = 0;    ///< frames so far that dropped fragments or truncated pixels
    std::uint64_t bytes = 0;             ///< GPU memory of the lists and the pool
};

/// GPU state of the A-buffer (TransparencyMode::ABuffer): per-pixel linked lists of translucent fragments, sorted
/// by depth and composited back to front by a full-screen resolve.
///
/// Two storage buffers, bound by every shader that appends at bindings kHeadsBinding and kNodesBinding (see
/// shaders/common/abuffer.glsl):
///  * the head buffer: an 8-word header (node counter, capacity, view width, pixel count, truncated pixels,
///    sample count) followed by two list heads per pixel: one list for surfaces (meshes) and one for depth-bounded
///    contributors (volumes, CSG results), so the latter can read the complete surface list while they append;
///  * the node pool: one uvec4 per fragment: premultiplied colour (two half2), depth (24 bits) with the MSAA
///    coverage mask (8 bits), and the next node.
///
/// The counter is reset by beginFrame(); the resolve empties every list it reads, so the lists start empty in the
/// next frame. Fragments that do not fit the pool are dropped and counted (stats()). The resolve composites each
/// MSAA sample with the fragments that cover it and writes the average to the pixel, so seams between triangles
/// and silhouettes stay correct at up to 8 samples.
class MVX_RENDERING_EXPORT ABufferTargets {
public:
    static constexpr int kHeadsBinding = 12;
    static constexpr int kNodesBinding = 13;
    static constexpr int kHeaderWords = 8;
    static constexpr std::uint32_t kNodeBytes = 16;
    /// Fragments the resolve sorts per pixel; the nearest ones are kept when a pixel has more.
    static constexpr int kMaxSortedFragments = 32;
    static constexpr int kMaxSamples = 8;
    static constexpr int kMaxNodesPerPixel = 64;
    /// Cap of the node pool; nodesPerPixel is lowered (with a warning) when a view would exceed it.
    static constexpr std::uint64_t kMaxPoolBytes = 512ull << 20;

    /// `nodesPerPixel` (1..kMaxNodesPerPixel) sizes the pool: average fragments per pixel it can hold.
    [[nodiscard]] static Result<std::unique_ptr<ABufferTargets>> create(GraphicsContext& graphics, Size size,
                                                                        int nodesPerPixel, int sampleCount);
    ~ABufferTargets();
    ABufferTargets(const ABufferTargets&) = delete;
    ABufferTargets& operator=(const ABufferTargets&) = delete;

    [[nodiscard]] Size size() const noexcept { return m_size; }
    [[nodiscard]] int sampleCount() const noexcept { return m_samples; }
    [[nodiscard]] int nodesPerPixel() const noexcept { return m_nodesPerPixel; }
    [[nodiscard]] std::uint32_t capacity() const noexcept { return m_capacity; }
    /// Unique per created object; caches of shader resource bindings key on it (addresses can repeat).
    [[nodiscard]] std::uint64_t generation() const noexcept { return m_generation; }
    [[nodiscard]] rhi::Buffer* headBuffer() const noexcept { return m_heads.get(); }
    [[nodiscard]] rhi::Buffer* nodeBuffer() const noexcept { return m_nodes.get(); }

    /// Appends the two storage-buffer bindings (kHeadsBinding, kNodesBinding) to `out`.
    void appendBindings(std::vector<rhi::ShaderResourceBinding>& out,
                        rhi::ShaderResourceBinding::StageFlags stages = rhi::ShaderResourceBinding::FragmentStage) const;

    /// Records the per-frame reset of the header (the node counter) into `updates`; the first call also empties
    /// every list. Call once per frame before anything appends.
    void beginFrame(rhi::ResourceUpdateBatch* updates);
    /// Draws the sorted composite into the render pass active on `cb` (descriptor `rp`, `sampleCount` samples) and
    /// empties the lists. Must run once per frame after everything has appended, over the whole view.
    void resolve(rhi::CommandBuffer* cb, rhi::RenderPassDescriptor* rp, int sampleCount);
    /// Reads the header back (outside a render pass, after resolve()) to update stats().
    void scheduleStatsReadback(rhi::CommandBuffer* cb);
    [[nodiscard]] ABufferStats stats() const noexcept { return m_stats; }
    /// A statistics readback has not completed yet. Hosted frames complete it only when a later frame reuses the
    /// slot, so hosts that render on demand need further frames (the engine sets FrameStats::redrawRequested).
    [[nodiscard]] bool statsPending() const noexcept { return m_inFlight > 0; }

private:
    ABufferTargets() = default;
    void onReadback(const std::vector<std::uint8_t>& data);

    struct Pending;
    GraphicsContext* m_graphics = nullptr;
    Size m_size;
    int m_samples = 1;
    int m_nodesPerPixel = 0;
    std::uint32_t m_capacity = 0;
    std::uint64_t m_generation = 0;
    std::int64_t m_tracked = 0;
    bool m_cleared = false;
    RhiPtr<rhi::Buffer> m_heads, m_nodes;
    RhiPtr<rhi::ShaderResourceBindings> m_srb;
    RhiPtr<rhi::GraphicsPipeline> m_pipeline;
    rhi::RenderPassDescriptor* m_pipelineRp = nullptr;
    int m_pipelineSamples = 0;
    rhi::Shader m_vs, m_fs;
    ABufferStats m_stats;
    std::shared_ptr<ABufferTargets*> m_self;   ///< cleared on destruction; readbacks in flight check it
    int m_inFlight = 0;
    bool m_justCompleted = false;   ///< a readback completed since the last scheduleStatsReadback()
    bool m_overflowWarned = false;
};

} // namespace mvx
