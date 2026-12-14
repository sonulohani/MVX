// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtTest>

#include <GpuTestSupport.hpp>

#include <cstring>
#include <thread>

#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/graphics/ShaderLoader.hpp>
#include <mvx/graphics/rhi/Native.hpp>

#include <mvx/detail/shaders_graphics_test.hpp>

using namespace mvx;

namespace {

using test::nativeHandles;

/// The textured-less triangle (position + colour, red) drawn into an offscreen target.
struct TriRig {
    RhiPtr<rhi::Buffer> vbuf, ubuf;
    RhiPtr<rhi::ShaderResourceBindings> srb;
    RhiPtr<rhi::GraphicsPipeline> pipeline;
    bool vertsUploaded = false;

    bool init(GraphicsContext& ctx, rhi::RenderPassDescriptor* rp, int samples = 1)
    {
        rhi::Device* dev = ctx.rhi();
        detail::registerShaders_graphics_test();
        auto vs = loadShader("triangle.vert");
        auto fs = loadShader("triangle.frag");
        if (!vs || !fs)
            return false;
        vbuf = adopt(dev->newBuffer(rhi::Buffer::Immutable, rhi::Buffer::VertexBuffer, 5 * 3 * sizeof(float)));
        ubuf = adopt(dev->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, 64));
        srb = adopt(dev->newShaderResourceBindings());
        pipeline = adopt(dev->newGraphicsPipeline());
        if (!vbuf->create() || !ubuf->create())
            return false;
        srb->setBindings({rhi::ShaderResourceBinding::uniformBuffer(0, rhi::ShaderResourceBinding::VertexStage, ubuf.get())});
        if (!srb->create())
            return false;
        pipeline->setShaderStages({{rhi::ShaderStage::Vertex, vs.value()}, {rhi::ShaderStage::Fragment, fs.value()}});
        rhi::VertexInputLayout layout;
        layout.setBindings({{5 * sizeof(float)}});
        layout.setAttributes({{0, 0, rhi::VertexInputAttribute::Float2, 0},
                              {0, 1, rhi::VertexInputAttribute::Float3, 2 * sizeof(float)}});
        pipeline->setVertexInputLayout(layout);
        pipeline->setSampleCount(samples);
        pipeline->setShaderResourceBindings(srb.get());
        pipeline->setRenderPassDescriptor(rp);
        return pipeline->create();
    }

    /// Records one pass drawing the (apex-up, red) triangle; `matrix` is the 16-float clip matrix.
    void draw(rhi::Device* dev, rhi::CommandBuffer* cb, rhi::TextureRenderTarget* rt, Size size, const float* matrix,
              rhi::Color clear)
    {
        rhi::ResourceUpdateBatch* up = dev->nextResourceUpdateBatch();
        if (!vertsUploaded) {
            // Interleaved position(2) + colour(3); apex up in NDC (+y up).
            static const float vertices[] = {
                0.0f, 0.8f, 1.f, 0.f, 0.f,
                -0.8f, -0.8f, 1.f, 0.f, 0.f,
                0.8f, -0.8f, 1.f, 0.f, 0.f,
            };
            up->uploadStaticBuffer(vbuf.get(), vertices);
            vertsUploaded = true;
        }
        up->updateDynamicBuffer(ubuf.get(), 0, 64, matrix);
        cb->beginPass(rt, clear, {1.0f, 0}, up);
        cb->setGraphicsPipeline(pipeline.get());
        cb->setViewport({0, 0, float(size.width()), float(size.height())});
        cb->setShaderResources();
        const rhi::CommandBuffer::VertexInput vin(vbuf.get(), 0);
        cb->setVertexInput(0, 1, &vin);
        cb->draw(3);
    }

    void release()
    {
        pipeline.reset();
        srb.reset();
        ubuf.reset();
        vbuf.reset();
    }
};

constexpr float kZeroMatrix[16] = {};
const rhi::Color kBlue = rhi::Color::fromRgb(0, 0, 255);

bool isRed(test::Color c) { return c == test::Color(255, 0, 0); }
bool isBlue(test::Color c) { return c == test::Color(0, 0, 255); }

/// A host application's command buffers: records hosted frames into its own VkCommandBuffers and submits
/// them itself, keeping up to kRing frames in flight.
class HostRig {
public:
    static constexpr int kRing = 3;

    explicit HostRig(GraphicsContext& hosted, const rhi::NativeDeviceInfo& n) : m_ctx(hosted), m_n(n)
    {
        VkCommandPoolCreateInfo pi{};
        pi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pi.queueFamilyIndex = n.queueFamilyIndex;
        if (vkCreateCommandPool(n.device, &pi, nullptr, &m_pool) != VK_SUCCESS)
            return;
        VkCommandBufferAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = m_pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = kRing;
        if (vkAllocateCommandBuffers(n.device, &ai, m_cmds) != VK_SUCCESS)
            return;
        for (auto& f : m_fences) {
            VkFenceCreateInfo fi{};
        fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
            fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            if (vkCreateFence(n.device, &fi, nullptr, &f) != VK_SUCCESS)
                return;
        }
        m_ok = true;
    }
    ~HostRig()
    {
        vkDeviceWaitIdle(m_n.device);
        for (auto f : m_fences)
            if (f)
                vkDestroyFence(m_n.device, f, nullptr);
        if (m_pool)
            vkDestroyCommandPool(m_n.device, m_pool, nullptr);
    }
    [[nodiscard]] bool ok() const { return m_ok; }

    /// One host frame: `record(cb)` runs between beginHostedFrame and endHostedFrame.
    template<class F>
    bool frame(F&& record)
    {
        return frames({&m_ctx}, [&](std::size_t, rhi::CommandBuffer* cb) { record(cb); });
    }

    /// One host frame with several views (contexts over one device) recording into the same command buffer,
    /// one after the other: `record(viewIndex, cb)` runs between that view's begin/endHostedFrame.
    template<class F>
    bool frames(const std::vector<GraphicsContext*>& views, F&& record)
    {
        const int i = m_next++ % kRing;
        vkWaitForFences(m_n.device, 1, &m_fences[i], VK_TRUE, UINT64_MAX);
        vkResetFences(m_n.device, 1, &m_fences[i]);
        vkResetCommandBuffer(m_cmds[i], 0);
        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (vkBeginCommandBuffer(m_cmds[i], &bi) != VK_SUCCESS)
            return false;
        for (std::size_t v = 0; v < views.size(); ++v) {
            auto cb = views[v]->beginHostedFrame(m_cmds[i]);
            if (!cb)
                return false;
            record(v, cb.value());
            if (!views[v]->endHostedFrame())
                return false;
        }
        if (vkEndCommandBuffer(m_cmds[i]) != VK_SUCCESS)
            return false;
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &m_cmds[i];
        return vkQueueSubmit(m_n.queue, 1, &si, m_fences[i]) == VK_SUCCESS;
    }
    void waitIdle() { vkQueueWaitIdle(m_n.queue); }

private:
    GraphicsContext& m_ctx;
    rhi::NativeDeviceInfo m_n;
    VkCommandPool m_pool = VK_NULL_HANDLE;
    VkCommandBuffer m_cmds[kRing] = {};
    VkFence m_fences[kRing] = {};
    int m_next = 0;
    bool m_ok = false;
};

/// Reads a whole texture back inside its own offscreen frame.
bool readTexture(GraphicsContext& ctx, rhi::Texture* tex, rhi::ReadbackResult& out)
{
    auto cb = ctx.beginOffscreenFrame();
    if (!cb)
        return false;
    bool done = false;
    out.completed = [&] { done = true; };
    rhi::ResourceUpdateBatch* rb = ctx.rhi()->nextResourceUpdateBatch();
    rb->readBackTexture(rhi::ReadbackDescription(tex), &out);
    cb.value()->resourceUpdate(rb);
    return ctx.endOffscreenFrame().ok() && done;
}

} // namespace

class TstGraphics : public QObject {
    Q_OBJECT
private slots:
    void contextAndCapabilities()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        QVERIFY(ctx->ownsDevice());
        QCOMPARE(std::string(ctx->rhi()->backendName()), std::string("Vulkan"));
        QVERIFY(!ctx->capabilities().deviceName.empty());
        QVERIFY(ctx->capabilities().maxTextureSize >= 4096);
        QVERIFY(ctx->capabilities().compute);
        qInfo() << "device:" << ctx->capabilities().deviceName.c_str()
                << "validation:" << ctx->validationActive();
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void adaptersAreListed()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        const auto adapters = GraphicsContext::enumerateAdapters();
        QVERIFY(!adapters.empty());
        // Invalid adapter index is a configuration error, not a crash.
        GraphicsConfig cfg = test::testGraphicsConfig();
        cfg.adapterIndex = 99;
        auto bad = GraphicsContext::createOwned(cfg, test::testLog());
        QVERIFY(!bad);
        QCOMPARE(bad.error().code, ErrorCode::InvalidConfiguration);
    }

    void bufferAndTextureCreation()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        rhi::Device* rhi = ctx->rhi();
        auto buf = adopt(rhi->newBuffer(rhi::Buffer::Immutable, rhi::Buffer::VertexBuffer, 1024));
        QVERIFY(buf->create());
        auto tex = adopt(rhi->newTexture(rhi::Texture::RGBA8, Size(64, 64)));
        QVERIFY(tex->create());
        if (ctx->capabilities().threeDimensionalTextures) {
            auto vol = adopt(rhi->newTexture(rhi::Texture::R8, 16, 16, 16, 1, rhi::Texture::ThreeDimensional));
            QVERIFY(vol->create());
        }
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void shaderLoading()
    {
        detail::registerShaders_graphics_test();
        auto good = loadShader("triangle.vert");
        QVERIFY(good.ok());
        QVERIFY(good.value().isValid());
        auto missing = loadShader("nope.vert");
        QVERIFY(!missing);
        QCOMPARE(missing.error().code, ErrorCode::ShaderError);
        auto missingFile = loadShader("/nonexistent/dir/nope.spv");
        QVERIFY(!missingFile);
        QCOMPARE(missingFile.error().code, ErrorCode::ShaderError);
    }

    void offscreenTriangleAndReadback()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        const Size size(64, 64);
        auto targetResult = OffscreenTarget::create(*ctx, size);
        QVERIFY2(targetResult.ok(), "offscreen target");
        auto target = std::move(targetResult).value();
        TriRig tri;
        QVERIFY(tri.init(*ctx, target->renderPassDescriptor()));

        auto cbResult = ctx->beginOffscreenFrame();
        QVERIFY(cbResult.ok());
        rhi::CommandBuffer* cb = cbResult.value();
        tri.draw(ctx->rhi(), cb, target->clearTarget(), size, ctx->clipSpaceCorrection().m.data(), kBlue);

        Image image;
        rhi::ResourceUpdateBatch* rb = ctx->rhi()->nextResourceUpdateBatch();
        target->enqueueReadback(rb, [&](Image img) { image = std::move(img); });
        cb->endPass(rb);
        QVERIFY(ctx->endOffscreenFrame().ok());

        QVERIFY(!image.isNull());
        QCOMPARE(image.size(), size);
        // Centre-low is inside the triangle (red); top-left corner is background (blue).
        QCOMPARE(test::pixelColor(image, 32, 48), test::Color(255, 0, 0));
        QCOMPARE(test::pixelColor(image, 2, 2), test::Color(0, 0, 255));
        // Apex is up: near the top the triangle is narrow, near the bottom it is wide.
        QCOMPARE(test::pixelColor(image, 10, 8), test::Color(0, 0, 255));
        QCOMPARE(test::pixelColor(image, 10, 56), test::Color(255, 0, 0));
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void computePipelineDispatchAndReadback()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        rhi::Device* rhi = ctx->rhi();
        if (!ctx->capabilities().compute)
            QSKIP("compute not supported");
        detail::registerShaders_graphics_test();
        auto cs = loadShader("fill.comp");
        QVERIFY(cs.ok());

        constexpr int count = 64;
        auto buf = adopt(rhi->newBuffer(rhi::Buffer::Static, rhi::Buffer::StorageBuffer, count * sizeof(std::uint32_t)));
        QVERIFY(buf->create());
        auto srb = adopt(rhi->newShaderResourceBindings());
        srb->setBindings({rhi::ShaderResourceBinding::bufferLoadStore(
            0, rhi::ShaderResourceBinding::ComputeStage, buf.get())});
        QVERIFY(srb->create());
        auto pipeline = adopt(rhi->newComputePipeline());
        pipeline->setShaderStage({rhi::ShaderStage::Compute, cs.value()});
        pipeline->setShaderResourceBindings(srb.get());
        QVERIFY(pipeline->create());

        auto cbResult = ctx->beginOffscreenFrame();
        QVERIFY(cbResult.ok());
        rhi::CommandBuffer* cb = cbResult.value();
        cb->beginComputePass();
        cb->setComputePipeline(pipeline.get());
        cb->setShaderResources();
        cb->dispatch(1, 1, 1);
        rhi::ReadbackResult rbResult;
        bool done = false;
        rbResult.completed = [&] { done = true; };
        rhi::ResourceUpdateBatch* rb = rhi->nextResourceUpdateBatch();
        rb->readBackBuffer(buf.get(), 0, count * sizeof(std::uint32_t), &rbResult);
        cb->endComputePass(rb);
        QVERIFY(ctx->endOffscreenFrame().ok());

        QVERIFY(done);
        QCOMPARE(rbResult.data.size(), std::size_t(count * sizeof(std::uint32_t)));
        std::uint32_t values[count];
        std::memcpy(values, rbResult.data.data(), sizeof(values));
        QCOMPARE(values[0], 0u);
        QCOMPARE(values[7], 14u);
        QCOMPARE(values[63], 126u);
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    // ---------------------------------------------------------------- adopted device

    void adoptedContextNeverDestroysTheDevice()
    {
        MVX_CONTEXT_OR_SKIP(owner);
        {
            auto adopted = GraphicsContext::adopt(nativeHandles(*owner), test::testLog());
            QVERIFY(adopted.ok());
            QVERIFY(!adopted.value()->ownsDevice());
            QCOMPARE(adopted.value()->capabilities().deviceName, owner->capabilities().deviceName);
            QVERIFY(adopted.value()->rhi() != owner->rhi());
            // Resources still alive when the adopted context goes away are released with it.
            auto buf = adopt(adopted.value()->rhi()->newBuffer(rhi::Buffer::Immutable, rhi::Buffer::VertexBuffer, 256));
            QVERIFY(buf->create());
            auto tex = adopt(adopted.value()->rhi()->newTexture(rhi::Texture::RGBA8, Size(8, 8)));
            QVERIFY(tex->create());
            adopted.value().reset();
            // buf and tex are orphaned now; their deletion below must be harmless.
        }
        // The owner's device must still be fully usable.
        auto buf = adopt(owner->rhi()->newBuffer(rhi::Buffer::Immutable, rhi::Buffer::VertexBuffer, 256));
        QVERIFY(buf->create());
        auto bad = GraphicsContext::adopt(rhi::NativeDeviceHandles{});
        QVERIFY(!bad.ok());
        MVX_VERIFY_NO_VALIDATION_MESSAGES(owner);
    }

    void resourceStatsTrackLiveAndRetiredObjects()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        rhi::Device* dev = ctx->rhi();
        const auto base = dev->resourceStats();
        auto buf = adopt(dev->newBuffer(rhi::Buffer::Immutable, rhi::Buffer::VertexBuffer, 256));
        QVERIFY(buf->create());
        QCOMPARE(dev->resourceStats().liveResources, base.liveResources + 1);
        buf.reset();   // deleteLater: the Vulkan objects are retired, the Resource itself is gone
        QCOMPARE(dev->resourceStats().liveResources, base.liveResources);
        QVERIFY(dev->resourceStats().pendingRetired > base.pendingRetired);
        dev->finish();   // everything retired is freed once the device is idle
        QCOMPARE(dev->resourceStats().pendingRetired, std::size_t(0));
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void resourcesCanBeDeletedConcurrentlyWithCreation()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        rhi::Device* dev = ctx->rhi();
        std::vector<rhi::Buffer*> buffers;
        for (int i = 0; i < 64; ++i) {
            buffers.push_back(dev->newBuffer(rhi::Buffer::Immutable, rhi::Buffer::VertexBuffer, 256));
            QVERIFY(buffers.back()->create());
        }
        std::thread deleter([&] {
            for (auto* b : buffers)
                b->deleteLater();
        });
        std::vector<RhiPtr<rhi::Buffer>> more;
        for (int i = 0; i < 64; ++i) {
            more.push_back(adopt(dev->newBuffer(rhi::Buffer::Immutable, rhi::Buffer::VertexBuffer, 256)));
            QVERIFY(more.back()->create());
        }
        deleter.join();
        more.clear();
        dev->finish();
        QCOMPARE(dev->resourceStats().liveResources, std::size_t(0));
        QCOMPARE(dev->resourceStats().pendingRetired, std::size_t(0));
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void adoptedContextRendersOffscreenWithAQueue()
    {
        MVX_CONTEXT_OR_SKIP(owner);
        auto adopted = GraphicsContext::adopt(nativeHandles(*owner), test::testLog());
        QVERIFY(adopted.ok());
        GraphicsContext& ctx = *adopted.value();
        const Size size(64, 64);
        auto target = OffscreenTarget::create(ctx, size);
        QVERIFY(target.ok());
        TriRig tri;
        QVERIFY(tri.init(ctx, target.value()->renderPassDescriptor()));
        auto cb = ctx.beginOffscreenFrame();
        QVERIFY(cb.ok());
        tri.draw(ctx.rhi(), cb.value(), target.value()->clearTarget(), size, ctx.clipSpaceCorrection().m.data(), kBlue);
        Image image;
        rhi::ResourceUpdateBatch* rb = ctx.rhi()->nextResourceUpdateBatch();
        target.value()->enqueueReadback(rb, [&](Image img) { image = std::move(img); });
        cb.value()->endPass(rb);
        QVERIFY(ctx.endOffscreenFrame().ok());
        QVERIFY(!image.isNull());
        QVERIFY(isRed(test::pixelColor(image, 32, 48)));
        QVERIFY(isBlue(test::pixelColor(image, 2, 2)));
        tri.release();
        target.value().reset();
        adopted.value().reset();
        MVX_VERIFY_NO_VALIDATION_MESSAGES(owner);
    }

    void adoptedContextWithoutAQueueCannotRunOffscreenFrames()
    {
        MVX_CONTEXT_OR_SKIP(owner);
        auto adopted = GraphicsContext::adopt(nativeHandles(*owner, false), test::testLog());
        QVERIFY(adopted.ok());
        QVERIFY(!adopted.value()->beginOffscreenFrame().ok());
    }

    void twoContextsCoexist()
    {
        MVX_CONTEXT_OR_SKIP(a);
        MVX_CONTEXT_OR_SKIP(b);
        QVERIFY(a->rhi() != b->rhi());
    }

    void deviceDestroyedWhileResourcesAreAlive()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        const Size size(32, 32);
        auto target = OffscreenTarget::create(*ctx, size);
        QVERIFY(target.ok());
        TriRig tri;
        QVERIFY(tri.init(*ctx, target.value()->renderPassDescriptor()));
        auto tex = adopt(ctx->rhi()->newTexture(rhi::Texture::RGBA8, Size(16, 16)));
        QVERIFY(tex->create());
        // Run one frame so retired/pooled state exists, then drop the context first.
        auto cb = ctx->beginOffscreenFrame();
        QVERIFY(cb.ok());
        tri.draw(ctx->rhi(), cb.value(), target.value()->clearTarget(), size, ctx->clipSpaceCorrection().m.data(), kBlue);
        cb.value()->endPass();
        QVERIFY(ctx->endOffscreenFrame().ok());
        ctx.reset();
        // Orphaned resources: deleting them afterwards is a no-op (no crash, no double free).
        tri.release();
        tex.reset();
        target.value().reset();
    }

    // ---------------------------------------------------------------- RHI behaviour

    void textureUploadReadbackRoundTrip()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        rhi::Device* dev = ctx->rhi();

        // RGBA8, whole texture
        {
            const Size size(7, 5); // odd size: rows are not 4-byte multiples for narrower formats
            std::vector<std::uint8_t> px(size.width() * size.height() * 4);
            for (std::size_t i = 0; i < px.size(); ++i)
                px[i] = static_cast<std::uint8_t>(i * 7 + 3);
            auto tex = adopt(dev->newTexture(rhi::Texture::RGBA8, size, 1, rhi::Texture::UsedAsTransferSource));
            QVERIFY(tex->create());
            auto cb = ctx->beginOffscreenFrame();
            QVERIFY(cb.ok());
            rhi::ResourceUpdateBatch* up = dev->nextResourceUpdateBatch();
            up->uploadTexture(tex.get(), rhi::TextureUploadDescription{
                                             {0, 0, rhi::TextureSubresourceUploadDescription(px.data(), std::uint32_t(px.size()))}});
            cb.value()->resourceUpdate(up);
            bool done = false;
            rhi::ReadbackResult res;
            res.completed = [&] { done = true; };
            rhi::ResourceUpdateBatch* rb = dev->nextResourceUpdateBatch();
            rb->readBackTexture(rhi::ReadbackDescription(tex.get()), &res);
            cb.value()->resourceUpdate(rb);
            QVERIFY(ctx->endOffscreenFrame().ok());
            QVERIFY(done);
            QCOMPARE(res.format, rhi::Texture::RGBA8);
            QCOMPARE(res.pixelSize, size);
            QVERIFY(res.data == px);
        }

        // R32F, whole texture
        {
            const Size size(9, 4);
            std::vector<float> px(size.width() * size.height());
            for (std::size_t i = 0; i < px.size(); ++i)
                px[i] = float(i) * 0.25f - 3.0f;
            auto tex = adopt(dev->newTexture(rhi::Texture::R32F, size, 1, rhi::Texture::UsedAsTransferSource));
            QVERIFY(tex->create());
            auto cb = ctx->beginOffscreenFrame();
            QVERIFY(cb.ok());
            rhi::ResourceUpdateBatch* up = dev->nextResourceUpdateBatch();
            up->uploadTexture(tex.get(), rhi::TextureUploadDescription{
                                             {0, 0, rhi::TextureSubresourceUploadDescription(px.data(), std::uint32_t(px.size() * 4))}});
            cb.value()->resourceUpdate(up);
            bool done = false;
            rhi::ReadbackResult res;
            res.completed = [&] { done = true; };
            rhi::ResourceUpdateBatch* rb = dev->nextResourceUpdateBatch();
            rb->readBackTexture(rhi::ReadbackDescription(tex.get()), &res);
            cb.value()->resourceUpdate(rb);
            QVERIFY(ctx->endOffscreenFrame().ok());
            QVERIFY(done);
            QCOMPARE(res.data.size(), px.size() * sizeof(float));
            QVERIFY(std::memcmp(res.data.data(), px.data(), res.data.size()) == 0);
        }

        // RGBA8 sub-rectangle upload keeps the rest of the texture
        {
            const Size size(8, 8);
            std::vector<std::uint8_t> base(8 * 8 * 4, 10), patch(3 * 2 * 4, 200);
            auto tex = adopt(dev->newTexture(rhi::Texture::RGBA8, size, 1, rhi::Texture::UsedAsTransferSource));
            QVERIFY(tex->create());
            auto cb = ctx->beginOffscreenFrame();
            QVERIFY(cb.ok());
            rhi::ResourceUpdateBatch* up = dev->nextResourceUpdateBatch();
            up->uploadTexture(tex.get(), rhi::TextureUploadDescription{
                                             {0, 0, rhi::TextureSubresourceUploadDescription(base.data(), std::uint32_t(base.size()))}});
            cb.value()->resourceUpdate(up);
            rhi::TextureSubresourceUploadDescription sub(patch.data(), std::uint32_t(patch.size()));
            sub.setSourceSize(Size(3, 2));
            sub.setDestinationTopLeft(Point(4, 5));
            up = dev->nextResourceUpdateBatch();
            up->uploadTexture(tex.get(), rhi::TextureUploadDescription{{0, 0, sub}});
            cb.value()->resourceUpdate(up);
            bool done = false;
            rhi::ReadbackResult res;
            res.completed = [&] { done = true; };
            rhi::ResourceUpdateBatch* rb = dev->nextResourceUpdateBatch();
            rb->readBackTexture(rhi::ReadbackDescription(tex.get()), &res);
            cb.value()->resourceUpdate(rb);
            QVERIFY(ctx->endOffscreenFrame().ok());
            QVERIFY(done && res.data.size() == base.size());
            auto at = [&](int x, int y) { return res.data[(y * 8 + x) * 4]; };
            QCOMPARE(int(at(0, 0)), 10);
            QCOMPARE(int(at(3, 5)), 10);
            QCOMPARE(int(at(4, 5)), 200);
            QCOMPARE(int(at(6, 6)), 200);
            QCOMPARE(int(at(7, 6)), 10);
            QCOMPARE(int(at(4, 7)), 10);
        }
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void threeDimensionalTextureSliceUpload()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        if (!ctx->capabilities().threeDimensionalTextures)
            QSKIP("3D textures not supported");
        rhi::Device* dev = ctx->rhi();
        const int w = 4, h = 4, d = 6;
        auto tex = adopt(dev->newTexture(rhi::Texture::R32F, w, h, d, 1, rhi::Texture::ThreeDimensional | rhi::Texture::UsedAsTransferSource));
        QVERIFY(tex->create());
        auto cb = ctx->beginOffscreenFrame();
        QVERIFY(cb.ok());
        std::vector<rhi::TextureUploadEntry> entries;
        std::vector<std::vector<float>> slices(d, std::vector<float>(w * h));
        for (int z = 0; z < d; ++z) {
            for (int i = 0; i < w * h; ++i)
                slices[z][i] = float(z * 100 + i);
            entries.emplace_back(z, 0, rhi::TextureSubresourceUploadDescription(slices[z].data(), std::uint32_t(w * h * 4)));
        }
        rhi::TextureUploadDescription desc;
        desc.setEntries(entries);
        rhi::ResourceUpdateBatch* up = dev->nextResourceUpdateBatch();
        up->uploadTexture(tex.get(), desc);
        cb.value()->resourceUpdate(up);
        QVERIFY(ctx->endOffscreenFrame().ok());
        // The upload of slices 1..5 must not disturb slice 0 (readback returns the z = 0 slice).
        rhi::ReadbackResult res;
        QVERIFY(readTexture(*ctx, tex.get(), res));
        QVERIFY(res.data.size() >= std::size_t(w * h * 4));
        QVERIFY(std::memcmp(res.data.data(), slices[0].data(), w * h * 4) == 0);
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void dynamicBufferUpdatesAcrossFrames()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        const Size size(32, 32);
        auto target = OffscreenTarget::create(*ctx, size);
        QVERIFY(target.ok());
        TriRig tri;
        QVERIFY(tri.init(*ctx, target.value()->renderPassDescriptor()));
        const int frames = ctx->capabilities().framesInFlight * 3 + 1;
        for (int f = 0; f < frames; ++f) {
            const bool draw = f % 2 == 0; // alternate between a visible triangle and a zero matrix
            auto cb = ctx->beginOffscreenFrame();
            QVERIFY(cb.ok());
            tri.draw(ctx->rhi(), cb.value(), target.value()->clearTarget(), size,
                     draw ? ctx->clipSpaceCorrection().m.data() : kZeroMatrix, kBlue);
            Image image;
            rhi::ResourceUpdateBatch* rb = ctx->rhi()->nextResourceUpdateBatch();
            target.value()->enqueueReadback(rb, [&](Image img) { image = std::move(img); });
            cb.value()->endPass(rb);
            QVERIFY(ctx->endOffscreenFrame().ok());
            QVERIFY(!image.isNull());
            const auto c = test::pixelColor(image, 16, 24);
            QVERIFY2(draw ? isRed(c) : isBlue(c), qPrintable(QString("frame %1: %2").arg(f).arg(c.name())));
        }
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void multisampledTargetResolves()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        const auto counts = ctx->rhi()->supportedSampleCounts();
        if (std::find(counts.begin(), counts.end(), 4) == counts.end())
            QSKIP("4x MSAA not supported");
        const Size size(64, 64);
        auto target = OffscreenTarget::create(*ctx, size, rhi::Texture::RGBA8, 4);
        QVERIFY(target.ok());
        QCOMPARE(target.value()->sampleCount(), 4);
        QVERIFY(target.value()->resolveTarget() != nullptr);
        TriRig tri;
        QVERIFY(tri.init(*ctx, target.value()->renderPassDescriptor(), 4));
        auto cb = ctx->beginOffscreenFrame();
        QVERIFY(cb.ok());
        tri.draw(ctx->rhi(), cb.value(), target.value()->clearTarget(), size, ctx->clipSpaceCorrection().m.data(), kBlue);
        cb.value()->endPass();
        cb.value()->beginPass(target.value()->resolveTarget(), rhi::Color::fromRgbF(0, 0, 0, 0), {1.0f, 0});
        cb.value()->endPass();
        Image image;
        rhi::ResourceUpdateBatch* rb = ctx->rhi()->nextResourceUpdateBatch();
        target.value()->enqueueReadback(rb, [&](Image img) { image = std::move(img); });
        cb.value()->resourceUpdate(rb);
        QVERIFY(ctx->endOffscreenFrame().ok());
        QVERIFY(!image.isNull());
        QVERIFY(isRed(test::pixelColor(image, 32, 48)));
        QVERIFY(isBlue(test::pixelColor(image, 2, 2)));
        // The slanted edge has partially covered pixels: resolved to a blend of red and blue.
        int blended = 0;
        for (int y = 0; y < size.height(); ++y)
            for (int x = 0; x < size.width(); ++x) {
                const auto c = test::pixelColor(image, x, y);
                if (!isRed(c) && !isBlue(c))
                    ++blended;
            }
        QVERIFY2(blended > 10, qPrintable(QString("blended pixels: %1").arg(blended)));
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void resourcesDeletedWhileTheFrameIsRecording()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        const Size size(32, 32);
        auto target = OffscreenTarget::create(*ctx, size);
        QVERIFY(target.ok());
        TriRig tri;
        QVERIFY(tri.init(*ctx, target.value()->renderPassDescriptor()));
        auto cb = ctx->beginOffscreenFrame();
        QVERIFY(cb.ok());
        tri.draw(ctx->rhi(), cb.value(), target.value()->clearTarget(), size, ctx->clipSpaceCorrection().m.data(), kBlue);
        Image image;
        rhi::ResourceUpdateBatch* rb = ctx->rhi()->nextResourceUpdateBatch();
        target.value()->enqueueReadback(rb, [&](Image img) { image = std::move(img); });
        cb.value()->endPass(rb);
        tri.release(); // the recorded commands still reference all of these
        QVERIFY(ctx->endOffscreenFrame().ok());
        QVERIFY(!image.isNull());
        QVERIFY(isRed(test::pixelColor(image, 16, 24)));
        // A few more frames recycle the slots and free the retired objects.
        for (int i = 0; i < 4; ++i) {
            auto c2 = ctx->beginOffscreenFrame();
            QVERIFY(c2.ok());
            QVERIFY(ctx->endOffscreenFrame().ok());
        }
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void bindingsInvalidateWhenAReferencedResourceIsDeleted()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        const Size size(32, 32);
        auto target = OffscreenTarget::create(*ctx, size);
        QVERIFY(target.ok());
        TriRig tri;
        QVERIFY(tri.init(*ctx, target.value()->renderPassDescriptor()));
        QVERIFY(tri.srb->isValid());

        // Deleting the uniform buffer the SRB references invalidates the SRB instead of leaving a dangling pointer.
        tri.ubuf.reset();
        QVERIFY(!tri.srb->isValid());
        QVERIFY(!tri.srb->bindings().front().data.buffer);
        QVERIFY(!tri.srb->create());   // cannot be rebuilt around a deleted buffer, and fails cleanly

        // Binding it inside a frame is skipped, not undefined behaviour.
        auto cb = ctx->beginOffscreenFrame();
        QVERIFY(cb.ok());
        cb.value()->beginPass(target.value()->clearTarget(), kBlue, {1.0f, 0});
        cb.value()->setGraphicsPipeline(tri.pipeline.get());
        cb.value()->setShaderResources();
        cb.value()->setShaderResources(tri.srb.get());
        cb.value()->endPass();
        QVERIFY(ctx->endOffscreenFrame().ok());

        // Deleting the SRB a pipeline was built from clears the pipeline's pointer to it.
        tri.srb.reset();
        auto cb2 = ctx->beginOffscreenFrame();
        QVERIFY(cb2.ok());
        cb2.value()->beginPass(target.value()->clearTarget(), kBlue, {1.0f, 0});
        cb2.value()->setGraphicsPipeline(tri.pipeline.get());
        cb2.value()->setShaderResources();
        tri.pipeline.reset();   // deleted while still the pipeline being recorded
        cb2.value()->setShaderResources();
        cb2.value()->endPass();
        QVERIFY(ctx->endOffscreenFrame().ok());
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void bindingsInvalidateWhenAReferencedResourceIsRecreated()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        rhi::Device* dev = ctx->rhi();
        auto ubuf = adopt(dev->newBuffer(rhi::Buffer::Dynamic, rhi::Buffer::UniformBuffer, 64));
        QVERIFY(ubuf->create());
        auto srb = adopt(dev->newShaderResourceBindings());
        srb->setBindings({rhi::ShaderResourceBinding::uniformBuffer(0, rhi::ShaderResourceBinding::VertexStage, ubuf.get())});
        QVERIFY(srb->create());
        QVERIFY(srb->isValid());
        QVERIFY(ubuf->create());   // recreate: the old VkBuffer is retired, the descriptor set is stale
        QVERIFY(!srb->isValid());
        QVERIFY(srb->create());    // rebuilding picks up the new buffer
        QVERIFY(srb->isValid());
        srb.reset();
        ubuf.reset();
        dev->finish();
        QCOMPARE(dev->resourceStats().liveResources, std::size_t(0));
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void renderTargetsReleaseWhenAnAttachmentIsDeleted()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        rhi::Device* dev = ctx->rhi();
        auto color = adopt(dev->newTexture(rhi::Texture::RGBA8, Size(16, 16), 1, rhi::Texture::RenderTarget));
        QVERIFY(color->create());
        rhi::TextureRenderTargetDescription desc(color.get());
        auto rt = adopt(dev->newTextureRenderTarget(desc));
        auto rp = adopt(rt->newCompatibleRenderPassDescriptor());
        rt->setRenderPassDescriptor(rp.get());
        QVERIFY(rt->create());

        // Passes against a target whose attachment is gone are skipped; nothing touches the freed texture.
        color.reset();
        QVERIFY(!rt->description().colorAttachments().front().texture);
        QVERIFY(!rt->create());
        auto cb = ctx->beginOffscreenFrame();
        QVERIFY(cb.ok());
        cb.value()->beginPass(rt.get(), kBlue, {1.0f, 0});
        cb.value()->endPass();
        QVERIFY(ctx->endOffscreenFrame().ok());

        // Deleting the render pass releases the framebuffer too, and the target forgets it.
        auto color2 = adopt(dev->newTexture(rhi::Texture::RGBA8, Size(16, 16), 1, rhi::Texture::RenderTarget));
        QVERIFY(color2->create());
        auto rt2 = adopt(dev->newTextureRenderTarget(rhi::TextureRenderTargetDescription(color2.get())));
        auto rp2 = adopt(rt2->newCompatibleRenderPassDescriptor());
        rt2->setRenderPassDescriptor(rp2.get());
        QVERIFY(rt2->create());
        rp2.reset();
        QVERIFY(!rt2->renderPassDescriptor());

        // Recreating an attachment invalidates the framebuffer; create() rebuilds it.
        auto rp3 = adopt(rt2->newCompatibleRenderPassDescriptor());
        rt2->setRenderPassDescriptor(rp3.get());
        QVERIFY(rt2->create());
        QVERIFY(color2->create());
        auto cb2 = ctx->beginOffscreenFrame();
        QVERIFY(cb2.ok());
        cb2.value()->beginPass(rt2.get(), kBlue, {1.0f, 0});   // framebuffer is stale: skipped
        cb2.value()->endPass();
        QVERIFY(ctx->endOffscreenFrame().ok());
        QVERIFY(rt2->create());
        dev->finish();
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void pipelinesTrackTheirSrbAndRenderPassBeforeCreate()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        rhi::Device* dev = ctx->rhi();
        auto target = OffscreenTarget::create(*ctx, Size(16, 16));
        QVERIFY(target.ok());
        auto srb = adopt(dev->newShaderResourceBindings());
        QVERIFY(srb->create());

        // The SRB is deleted after being set but before create(): create() fails cleanly, no dangling pointer.
        auto gp = adopt(dev->newGraphicsPipeline());
        gp->setShaderResourceBindings(srb.get());
        gp->setRenderPassDescriptor(target.value()->renderPassDescriptor());
        srb.reset();
        QVERIFY(!gp->create());

        auto srb2 = adopt(dev->newShaderResourceBindings());
        QVERIFY(srb2->create());
        auto cp = adopt(dev->newComputePipeline());
        cp->setShaderResourceBindings(srb2.get());
        srb2.reset();
        QVERIFY(!cp->create());

        // Re-pointing releases the old link: deleting the previous SRB must not touch the pipeline.
        auto a = adopt(dev->newShaderResourceBindings());
        auto b = adopt(dev->newShaderResourceBindings());
        QVERIFY(a->create() && b->create());
        auto gp2 = adopt(dev->newGraphicsPipeline());
        gp2->setShaderResourceBindings(a.get());
        gp2->setShaderResourceBindings(b.get());
        a.reset();
        QCOMPARE(dev->resourceStats().liveResources > 0, true);
        gp2.reset();   // unlinks from b
        b.reset();     // must not notify a deleted pipeline
        dev->finish();
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void hostedFramesInAnExternallyBeganCommandBuffer()
    {
        MVX_CONTEXT_OR_SKIP(owner);
        auto adopted = GraphicsContext::adopt(nativeHandles(*owner), test::testLog());
        QVERIFY(adopted.ok());
        GraphicsContext& ctx = *adopted.value();
        HostRig host(ctx, rhi::nativeDevice(*owner->rhi()));
        QVERIFY(host.ok());
        const Size size(64, 64);
        auto target = OffscreenTarget::create(ctx, size);
        QVERIFY(target.ok());
        TriRig tri;
        QVERIFY(tri.init(ctx, target.value()->renderPassDescriptor()));

        int delivered = 0;
        Image image;
        QVERIFY(host.frame([&](rhi::CommandBuffer* cb) {
            tri.draw(ctx.rhi(), cb, target.value()->clearTarget(), size, ctx.clipSpaceCorrection().m.data(), kBlue);
            rhi::ResourceUpdateBatch* rb = ctx.rhi()->nextResourceUpdateBatch();
            target.value()->enqueueReadback(rb, [&](Image img) {
                image = std::move(img);
                ++delivered;
            });
            cb->endPass(rb);
        }));
        // Readbacks arrive N host frames later; keep presenting (empty) frames.
        for (int i = 0; i < 8 && delivered == 0; ++i)
            QVERIFY(host.frame([](rhi::CommandBuffer*) {}));
        host.waitIdle();
        QCOMPARE(delivered, 1);
        QVERIFY(!image.isNull());
        QVERIFY(isRed(test::pixelColor(image, 32, 48)));
        QVERIFY(isBlue(test::pixelColor(image, 2, 2)));

        // Several frames in flight at once with a dynamic uniform buffer rewritten every frame.
        std::vector<Image> images(7);
        std::vector<int> got(images.size(), 0);
        for (std::size_t f = 0; f < images.size(); ++f) {
            const bool drawIt = f % 2 == 0;
            QVERIFY(host.frame([&](rhi::CommandBuffer* cb) {
                tri.draw(ctx.rhi(), cb, target.value()->clearTarget(), size,
                         drawIt ? ctx.clipSpaceCorrection().m.data() : kZeroMatrix, kBlue);
                rhi::ResourceUpdateBatch* rb = ctx.rhi()->nextResourceUpdateBatch();
                target.value()->enqueueReadback(rb, [&images, &got, f](Image img) {
                    images[f] = std::move(img);
                    ++got[f];
                });
                cb->endPass(rb);
            }));
        }
        for (int i = 0; i < 8; ++i)
            QVERIFY(host.frame([](rhi::CommandBuffer*) {}));
        host.waitIdle();
        for (std::size_t f = 0; f < images.size(); ++f) {
            QCOMPARE(got[f], 1);
            const auto c = test::pixelColor(images[f], 32, 48);
            QVERIFY2(f % 2 == 0 ? isRed(c) : isBlue(c), qPrintable(QString("host frame %1: %2").arg(f).arg(c.name())));
        }
        MVX_VERIFY_NO_VALIDATION_MESSAGES(owner);
    }

    // ---------------------------------------------------------------- shared device (ADR-0014)

    void adoptedContextsOverOneDeviceShareTheRhiDevice()
    {
        MVX_CONTEXT_OR_SKIP(owner);
        auto a = GraphicsContext::adopt(nativeHandles(*owner), test::testLog());
        auto b = GraphicsContext::adopt(nativeHandles(*owner), test::testLog());
        QVERIFY(a.ok() && b.ok());
        QVERIFY(a.value()->rhi() == b.value()->rhi());
        QVERIFY(a.value()->sharedResources() == b.value()->sharedResources());
        QVERIFY(a.value()->rhi() != owner->rhi());   // the owner wraps the device it created: a separate wrapper
        QCOMPARE(a.value()->sharedResources()->viewCount(), 2);

        // one accounting for all views
        const auto before = a.value()->trackedGpuBytes();
        a.value()->trackAllocation(1000);
        QCOMPARE(b.value()->trackedGpuBytes(), before + 1000);
        b.value()->trackAllocation(-1000);
        QCOMPARE(a.value()->trackedGpuBytes(), before);

        // a context with a longer frame ring than the shared device, or on another thread, gets its own wrapper
        rhi::NativeDeviceHandles longer = nativeHandles(*owner);
        longer.hostFramesInFlight = 6;
        auto c = GraphicsContext::adopt(longer, Log());   // the fallback warning is expected here
        QVERIFY(c.ok());
        QVERIFY(c.value()->rhi() != a.value()->rhi());
        std::unique_ptr<GraphicsContext> other;
        std::thread([&] {
            auto r = GraphicsContext::adopt(nativeHandles(*owner), Log());
            if (r)
                other = std::move(r).value();
        }).join();
        QVERIFY(other);
        QVERIFY(other->rhi() != a.value()->rhi());
        other.reset();   // destroyed on this thread: harmless
        c.value().reset();

        // dropping one view leaves the other fully working; the device wrapper goes with the last one
        rhi::Device* shared = a.value()->rhi();
        a.value().reset();
        QCOMPARE(b.value()->sharedResources()->viewCount(), 1);
        QVERIFY(b.value()->rhi() == shared);
        auto buf = adopt(b.value()->rhi()->newBuffer(rhi::Buffer::Immutable, rhi::Buffer::VertexBuffer, 256));
        QVERIFY(buf->create());
        std::weak_ptr<SharedGpuResources> weak = b.value()->sharedResources();
        buf.reset();
        b.value().reset();
        QVERIFY(weak.expired());
        auto again = GraphicsContext::adopt(nativeHandles(*owner), test::testLog());   // registry entry is gone: fresh wrapper
        QVERIFY(again.ok());
        QCOMPARE(again.value()->sharedResources()->viewCount(), 1);
        MVX_VERIFY_NO_VALIDATION_MESSAGES(owner);
    }

    void createdSharedContextsShareAnOwnedDeviceAndCachesAreReferenceCounted()
    {
        MVX_CONTEXT_OR_SKIP(first);
        auto second = GraphicsContext::createShared(first->sharedResources(), test::testLog());
        QVERIFY(second.ok());
        QVERIFY(second.value()->rhi() == first->rhi());
        QVERIFY(second.value()->ownsDevice());
        QCOMPARE(first->sharedResources()->viewCount(), 2);
        QVERIFY(!GraphicsContext::createShared(nullptr).ok());

        struct Probe {
            Probe(std::shared_ptr<SharedGpuResources> h, bool* flag) : hub(std::move(h)), destroyed(flag) {}
            ~Probe() { *destroyed = true; }
            std::shared_ptr<SharedGpuResources> hub;
            bool* destroyed;
        };
        bool destroyed = false;
        int made = 0;
        auto factory = [&] {
            ++made;
            return std::make_shared<Probe>(first->sharedResources(), &destroyed);
        };
        const int keyA = 0, keyB = 0;
        auto p1 = first->sharedResources()->acquire<Probe>(&keyA, factory);
        auto p2 = second.value()->sharedResources()->acquire<Probe>(&keyA, factory);
        QVERIFY(p1 == p2);
        QCOMPARE(made, 1);
        bool destroyedB = false;
        auto other = first->sharedResources()->acquire<Probe>(
            &keyB, [&] { return std::make_shared<Probe>(first->sharedResources(), &destroyedB); });
        QVERIFY(other != p1);
        QCOMPARE(first->sharedResources()->liveCacheCount(), std::size_t(2));
        other.reset();
        QVERIFY(destroyedB);
        p1.reset();
        QVERIFY(!destroyed);   // p2 still holds the first cache
        QCOMPARE(first->sharedResources()->liveCacheCount(), std::size_t(1));
        p2.reset();
        QVERIFY(destroyed);

        // two views record offscreen frames one after the other on the one device
        for (GraphicsContext* c : {first.get(), second.value().get()}) {
            auto cb = c->beginOffscreenFrame();
            QVERIFY(cb.ok());
            QVERIFY(c->endOffscreenFrame().ok());
        }
        // a cache keeps the device alive; the device (and an owned VkDevice) dies with the last holder
        bool destroyed2 = false;
        auto probe = first->sharedResources()->acquire<Probe>(&keyA, [&] {
            return std::make_shared<Probe>(first->sharedResources(), &destroyed2);
        });
        std::weak_ptr<SharedGpuResources> weak = first->sharedResources();
        first.reset();
        second.value().reset();
        QVERIFY(!weak.expired());
        QVERIFY(probe->hub->device() != nullptr);
        probe.reset();
        QVERIFY(destroyed2);
        QVERIFY(weak.expired());
    }

    void viewsOfOneHostFrameShareTheFrameSlot()
    {
        MVX_CONTEXT_OR_SKIP(owner);
        auto a = GraphicsContext::adopt(nativeHandles(*owner), test::testLog());
        auto b = GraphicsContext::adopt(nativeHandles(*owner), test::testLog());
        QVERIFY(a.ok() && b.ok());
        GraphicsContext& va = *a.value();
        GraphicsContext& vb = *b.value();
        QVERIFY(va.rhi() == vb.rhi());
        HostRig host(va, rhi::nativeDevice(*owner->rhi()));
        QVERIFY(host.ok());
        const Size size(64, 64);
        auto ta = OffscreenTarget::create(va, size);
        auto tb = OffscreenTarget::create(vb, size);
        QVERIFY(ta.ok() && tb.ok());
        TriRig ra, rb;
        QVERIFY(ra.init(va, ta.value()->renderPassDescriptor()));
        auto rbPtr = std::make_unique<TriRig>();
        QVERIFY(rbPtr->init(vb, tb.value()->renderPassDescriptor()));

        const std::uint64_t slots0 = va.rhi()->frameCount();
        constexpr int kFrames = 9;
        struct Got { Image img; int n = 0; };
        std::vector<Got> got(kFrames * 2);
        for (int f = 0; f < kFrames; ++f) {
            // view A draws on even frames, view B on odd ones (dynamic uniform data differs every frame)
            QVERIFY(host.frames({&va, &vb}, [&](std::size_t v, rhi::CommandBuffer* cb) {
                GraphicsContext& ctx = v == 0 ? va : vb;
                TriRig& rig = v == 0 ? ra : *rbPtr;
                OffscreenTarget& t = v == 0 ? *ta.value() : *tb.value();
                const bool drawIt = (f % 2 == 0) == (v == 0);
                rig.draw(ctx.rhi(), cb, t.clearTarget(), size, drawIt ? ctx.clipSpaceCorrection().m.data() : kZeroMatrix, kBlue);
                rhi::ResourceUpdateBatch* rbatch = ctx.rhi()->nextResourceUpdateBatch();
                Got* g = &got[static_cast<std::size_t>(f * 2) + v];
                t.enqueueReadback(rbatch, [g](Image img) {
                    g->img = std::move(img);
                    ++g->n;
                });
                cb->endPass(rbatch);
            }));
            if (f == 3) {
                rbPtr.reset();   // a view deletes everything its in-flight frames used (retired, not freed)
                rbPtr = std::make_unique<TriRig>();
                QVERIFY(rbPtr->init(vb, tb.value()->renderPassDescriptor()));
            }
        }
        // Two views per host frame advanced the slot ring once per host frame, not twice.
        QCOMPARE(va.rhi()->frameCount() - slots0, std::uint64_t(kFrames));
        for (int i = 0; i < 8; ++i)
            QVERIFY(host.frames({&va}, [](std::size_t, rhi::CommandBuffer*) {}));
        host.waitIdle();
        for (int f = 0; f < kFrames; ++f)
            for (std::size_t v = 0; v < 2; ++v) {
                const Got& g = got[static_cast<std::size_t>(f * 2) + v];
                QCOMPARE(g.n, 1);
                const bool drawIt = (f % 2 == 0) == (v == 0);
                const auto c = test::pixelColor(g.img, 32, 48);
                QVERIFY2(drawIt ? isRed(c) : isBlue(c),
                         qPrintable(QString("frame %1 view %2: %3").arg(f).arg(v).arg(c.name())));
            }
        MVX_VERIFY_NO_VALIDATION_MESSAGES(owner);
    }

    void aViewThatRepeatsInOneHostFrameOrChangesCommandBufferAdvancesTheSlot()
    {
        MVX_CONTEXT_OR_SKIP(owner);
        auto a = GraphicsContext::adopt(nativeHandles(*owner), test::testLog());
        QVERIFY(a.ok());
        GraphicsContext& va = *a.value();
        HostRig host(va, rhi::nativeDevice(*owner->rhi()));
        QVERIFY(host.ok());
        const std::uint64_t base = va.rhi()->frameCount();
        // the same view twice in one command buffer is two host frames (it would overwrite its own slot data)
        QVERIFY(host.frames({&va, &va}, [](std::size_t, rhi::CommandBuffer*) {}));
        QCOMPARE(va.rhi()->frameCount() - base, std::uint64_t(2));
        // every single-view frame advances, as before
        for (int i = 0; i < 4; ++i)
            QVERIFY(host.frame([](rhi::CommandBuffer*) {}));
        QCOMPARE(va.rhi()->frameCount() - base, std::uint64_t(6));
        host.waitIdle();
    }

    void uploadStampsOrderViewsThatShareResources()
    {
        MVX_CONTEXT_OR_SKIP(owner);
        auto a = GraphicsContext::adopt(nativeHandles(*owner), test::testLog());
        auto b = GraphicsContext::adopt(nativeHandles(*owner), test::testLog());
        QVERIFY(a.ok() && b.ok());
        GraphicsContext& va = *a.value();
        GraphicsContext& vb = *b.value();
        rhi::Device* dev = va.rhi();
        HostRig host(va, rhi::nativeDevice(*owner->rhi()));
        QVERIFY(host.ok());

        QVERIFY(dev->isAvailable({}));   // nothing pending
        QVERIFY(!dev->recordingStamp().recording);   // outside a frame

        rhi::Device::RecordingStamp hostedStamp;
        QVERIFY(host.frames({&va, &vb}, [&](std::size_t v, rhi::CommandBuffer*) {
            if (v == 0) {
                hostedStamp = dev->recordingStamp();
                QVERIFY(hostedStamp.recording != 0 && !hostedStamp.synchronous);
            } else {
                QVERIFY(dev->isAvailable(hostedStamp));   // later in the same command buffer: recorded before use
            }
        }));
        // the next host frame (another command buffer, submitted afterwards) may use it too
        QVERIFY(host.frame([&](rhi::CommandBuffer*) { QVERIFY(dev->isAvailable(hostedStamp)); }));

        // an engine-managed offscreen frame runs at once, possibly before the host submits: not usable until retired
        {
            auto cb = vb.beginOffscreenFrame();
            QVERIFY(cb.ok());
            QVERIFY(!dev->isAvailable(hostedStamp));
            const auto sync = dev->recordingStamp();
            QVERIFY(sync.synchronous);
            QVERIFY(dev->isAvailable(sync));
            QVERIFY(vb.endOffscreenFrame().ok());
            QVERIFY(dev->isAvailable(sync));   // completed
        }
        host.waitIdle();
        int frames = 0;
        for (; frames < 10; ++frames) {
            auto cb = vb.beginOffscreenFrame();
            QVERIFY(cb.ok());
            const bool ok = dev->isAvailable(hostedStamp);
            QVERIFY(vb.endOffscreenFrame().ok());
            if (ok)
                break;
        }
        QVERIFY2(frames < 10 && frames >= 1, "the hosted recording never became available to offscreen frames");
        QVERIFY(host.frame([&](rhi::CommandBuffer*) {
            QVERIFY(dev->isAvailable(hostedStamp));
        }));
        host.waitIdle();
        MVX_VERIFY_NO_VALIDATION_MESSAGES(owner);
    }

    void resourcesDeletedWhileHostedFramesAreInFlight()
    {
        MVX_CONTEXT_OR_SKIP(owner);
        auto adopted = GraphicsContext::adopt(nativeHandles(*owner), test::testLog());
        QVERIFY(adopted.ok());
        GraphicsContext& ctx = *adopted.value();
        HostRig host(ctx, rhi::nativeDevice(*owner->rhi()));
        QVERIFY(host.ok());
        const Size size(32, 32);
        auto target = OffscreenTarget::create(ctx, size);
        QVERIFY(target.ok());
        auto tri = std::make_unique<TriRig>();
        QVERIFY(tri->init(ctx, target.value()->renderPassDescriptor()));

        Image image;
        int delivered = 0;
        QVERIFY(host.frame([&](rhi::CommandBuffer* cb) {
            tri->draw(ctx.rhi(), cb, target.value()->clearTarget(), size, ctx.clipSpaceCorrection().m.data(), kBlue);
            rhi::ResourceUpdateBatch* rb = ctx.rhi()->nextResourceUpdateBatch();
            target.value()->enqueueReadback(rb, [&](Image img) {
                image = std::move(img);
                ++delivered;
            });
            cb->endPass(rb);
        }));
        // The frame is submitted (possibly still executing): delete everything it used.
        tri.reset();
        for (int i = 0; i < 8 && delivered == 0; ++i)
            QVERIFY(host.frame([](rhi::CommandBuffer*) {}));
        host.waitIdle();
        QCOMPARE(delivered, 1);
        QVERIFY(isRed(test::pixelColor(image, 16, 24)));
        MVX_VERIFY_NO_VALIDATION_MESSAGES(owner);
    }
};

QTEST_GUILESS_MAIN(TstGraphics)
#include "tst_graphics.moc"
