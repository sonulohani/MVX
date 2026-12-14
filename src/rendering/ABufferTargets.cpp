// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/rendering/ABufferTargets.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <string>
#include <utility>

#include <mvx/graphics/ShaderLoader.hpp>
#include "ShaderRegistration.hpp"

namespace mvx {

namespace {
std::atomic<std::uint64_t> g_generation{0};
constexpr std::uint32_t kEmpty = 0xFFFFFFFFu;
} // namespace

/// A stats readback in flight. It owns itself (deleted when it completes) and reaches the targets through `owner`,
/// which the targets clear when they are destroyed first (for example when the view is resized).
struct ABufferTargets::Pending {
    rhi::ReadbackResult result;
    std::shared_ptr<ABufferTargets*> owner;
};

ABufferTargets::~ABufferTargets()
{
    if (m_self)
        *m_self = nullptr;
    if (m_graphics && m_tracked)
        m_graphics->trackAllocation(-m_tracked);
}

Result<std::unique_ptr<ABufferTargets>> ABufferTargets::create(GraphicsContext& gfx, Size size, int nodesPerPixel,
                                                               int sampleCount)
{
    rhi::Device* rhi = gfx.rhi();
    if (size.width() <= 0 || size.height() <= 0)
        return makeError(ErrorCode::InvalidArgument, "the A-buffer needs a non-empty view");
    if (nodesPerPixel < 1 || nodesPerPixel > kMaxNodesPerPixel)
        return makeError(ErrorCode::InvalidArgument, "the A-buffer supports 1 to 64 nodes per pixel");
    if (sampleCount < 1 || sampleCount > kMaxSamples)
        return makeError(ErrorCode::Unsupported, "the A-buffer supports at most 8 MSAA samples");
    if (!rhi->isFeatureSupported(rhi::Feature::FragmentStoresAndAtomics))
        return makeError(ErrorCode::Unsupported, "the device lacks fragment shader stores and atomics");
    registerRenderingShaders();
    auto vs = loadShader("oit_composite.vert");
    auto fs = loadShader("abuffer_resolve.frag");
    if (!vs || !fs)
        return makeError(ErrorCode::ResourceCreationFailed, "A-buffer shaders are missing from the build");

    const std::uint64_t pixels = static_cast<std::uint64_t>(size.width()) * static_cast<std::uint64_t>(size.height());
    const std::uint64_t headBytes = (kHeaderWords + 2 * pixels) * sizeof(std::uint32_t);
    std::uint64_t nodes = pixels * static_cast<std::uint64_t>(nodesPerPixel);
    if (nodes * kNodeBytes > kMaxPoolBytes) {
        const auto reduced = static_cast<int>(std::max<std::uint64_t>(kMaxPoolBytes / kNodeBytes / pixels, 1));
        gfx.log().warning("A-buffer: " + std::to_string(nodesPerPixel) + " nodes per pixel exceed the " +
                          std::to_string(kMaxPoolBytes >> 20) + " MiB pool cap at " + std::to_string(size.width()) +
                          "x" + std::to_string(size.height()) + "; using " + std::to_string(reduced));
        nodesPerPixel = reduced;
        nodes = pixels * static_cast<std::uint64_t>(nodesPerPixel);
    }
    if (headBytes > 0xFFFFFFFFull || nodes * kNodeBytes > 0xFFFFFFFFull)
        return makeError(ErrorCode::Unsupported, "the view is too large for the A-buffer");

    std::unique_ptr<ABufferTargets> t(new ABufferTargets);
    t->m_graphics = &gfx;
    t->m_size = size;
    t->m_samples = sampleCount;
    t->m_nodesPerPixel = nodesPerPixel;
    t->m_capacity = static_cast<std::uint32_t>(nodes);
    t->m_generation = ++g_generation;
    t->m_vs = vs.value();
    t->m_fs = fs.value();
    t->m_heads = adopt(rhi->newBuffer(rhi::Buffer::Static, rhi::Buffer::StorageBuffer, static_cast<std::uint32_t>(headBytes)));
    t->m_nodes = adopt(rhi->newBuffer(rhi::Buffer::Static, rhi::Buffer::StorageBuffer,
                                      static_cast<std::uint32_t>(nodes * kNodeBytes)));
    if (!t->m_heads->create() || !t->m_nodes->create())
        return makeError(ErrorCode::ResourceCreationFailed, "A-buffer storage creation failed");
    t->m_tracked = static_cast<std::int64_t>(headBytes + nodes * kNodeBytes);
    gfx.trackAllocation(t->m_tracked);
    t->m_stats.capacity = t->m_capacity;
    t->m_stats.bytes = static_cast<std::uint64_t>(t->m_tracked);

    t->m_srb = adopt(rhi->newShaderResourceBindings());
    std::vector<rhi::ShaderResourceBinding> bindings;
    t->appendBindings(bindings);
    t->m_srb->setBindings(std::move(bindings));
    if (!t->m_srb->create())
        return makeError(ErrorCode::ResourceCreationFailed, "A-buffer bindings creation failed");
    return t;
}

void ABufferTargets::appendBindings(std::vector<rhi::ShaderResourceBinding>& out,
                                    rhi::ShaderResourceBinding::StageFlags stages) const
{
    out.push_back(rhi::ShaderResourceBinding::bufferLoadStore(kHeadsBinding, stages, m_heads.get()));
    out.push_back(rhi::ShaderResourceBinding::bufferLoadStore(kNodesBinding, stages, m_nodes.get()));
}

void ABufferTargets::beginFrame(rhi::ResourceUpdateBatch* up)
{
    const std::uint32_t pixels = static_cast<std::uint32_t>(m_size.width()) * static_cast<std::uint32_t>(m_size.height());
    if (!m_cleared) {
        // Every list starts empty; afterwards the resolve empties the lists it reads.
        std::vector<std::uint32_t> heads(kHeaderWords + 2 * static_cast<std::size_t>(pixels), kEmpty);
        std::fill(heads.begin(), heads.begin() + kHeaderWords, 0u);
        up->uploadStaticBuffer(m_heads.get(), heads.data());
        m_cleared = true;
    }
    const std::uint32_t header[kHeaderWords] = {0u, m_capacity, static_cast<std::uint32_t>(m_size.width()), pixels,
                                                0u, static_cast<std::uint32_t>(m_samples), 0u, 0u};
    up->uploadStaticBuffer(m_heads.get(), 0, sizeof header, header);
}

void ABufferTargets::resolve(rhi::CommandBuffer* cb, rhi::RenderPassDescriptor* rp, int sampleCount)
{
    if (!m_pipeline || m_pipelineRp != rp || m_pipelineSamples != sampleCount) {
        auto p = adopt(m_graphics->rhi()->newGraphicsPipeline());
        p->setShaderStages({{rhi::ShaderStage::Vertex, m_vs}, {rhi::ShaderStage::Fragment, m_fs}});
        p->setVertexInputLayout({});
        p->setSampleCount(sampleCount);
        p->setTopology(rhi::GraphicsPipeline::Triangles);
        p->setCullMode(rhi::GraphicsPipeline::None);
        p->setDepthTest(false);
        p->setDepthWrite(false);
        rhi::GraphicsPipeline::TargetBlend blend;   // the resolved colour is premultiplied
        blend.enable = true;
        blend.srcColor = blend.srcAlpha = rhi::GraphicsPipeline::One;
        blend.dstColor = blend.dstAlpha = rhi::GraphicsPipeline::OneMinusSrcAlpha;
        p->setTargetBlends({blend});
        p->setShaderResourceBindings(m_srb.get());
        p->setRenderPassDescriptor(rp);
        if (!p->create()) {
            m_graphics->log().error("A-buffer resolve pipeline creation failed");
            return;
        }
        m_pipeline = std::move(p);
        m_pipelineRp = rp;
        m_pipelineSamples = sampleCount;
    }
    cb->setGraphicsPipeline(m_pipeline.get());
    cb->setShaderResources(m_srb.get());
    cb->draw(3);
}

void ABufferTargets::scheduleStatsReadback(rhi::CommandBuffer* cb)
{
    rhi::Device* rhi = m_graphics->rhi();
    if (!rhi->isFeatureSupported(rhi::Feature::ReadBackNonUniformBuffer))
        return;
    if (m_inFlight > 0)
        return;   // one readback at a time: the statistics trail the frames by the GPU's latency anyway
    if (std::exchange(m_justCompleted, false) && !rhi->recordingStamp().synchronous)
        return;   // a hosted frame that only exists to collect the last readback: do not start another one, or an
                  // on-demand host would keep rendering a still scene (statsPending() asks it for frames)
    if (!m_self)
        m_self = std::make_shared<ABufferTargets*>(this);
    auto* p = new Pending{{}, m_self};
    p->result.completed = [p] {
        if (ABufferTargets* self = *p->owner) {
            --self->m_inFlight;
            self->m_justCompleted = true;
            self->onReadback(p->result.data);
        }
        delete p;
    };
    ++m_inFlight;
    rhi::ResourceUpdateBatch* batch = rhi->nextResourceUpdateBatch();
    batch->readBackBuffer(m_heads.get(), 0, kHeaderWords * sizeof(std::uint32_t), &p->result);
    cb->resourceUpdate(batch);
}

void ABufferTargets::onReadback(const std::vector<std::uint8_t>& data)
{
    if (data.size() < kHeaderWords * sizeof(std::uint32_t))
        return;
    std::uint32_t h[kHeaderWords];
    std::memcpy(h, data.data(), sizeof h);
    m_stats.fragments = h[0];
    m_stats.droppedFragments = h[0] > m_capacity ? h[0] - m_capacity : 0u;
    m_stats.truncatedPixels = h[4];
    if (m_stats.droppedFragments || m_stats.truncatedPixels) {
        ++m_stats.overflowFrames;
        if (!m_overflowWarned)
            m_graphics->log().warning(
                "A-buffer overflow: " + std::to_string(m_stats.droppedFragments) + " fragments did not fit the pool of " +
                std::to_string(m_capacity) + " nodes and " + std::to_string(m_stats.truncatedPixels) +
                " pixels had more than " + std::to_string(kMaxSortedFragments) +
                " fragments (raise RenderConfig::aBufferNodesPerPixel); reported once");
        m_overflowWarned = true;
    }
}

} // namespace mvx
