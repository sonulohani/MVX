// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <QtTest>

#include <GpuTestSupport.hpp>

#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/graphics/ShaderLoader.hpp>

using namespace mvx;

class TstGraphics : public QObject {
    Q_OBJECT
private slots:
    void contextAndCapabilities()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        QVERIFY(ctx->ownsDevice());
        QCOMPARE(ctx->rhi()->backend(), QRhi::Vulkan);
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
        QRhi* rhi = ctx->rhi();
        auto buf = adopt(rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, 1024));
        QVERIFY(buf->create());
        auto tex = adopt(rhi->newTexture(QRhiTexture::RGBA8, QSize(64, 64)));
        QVERIFY(tex->create());
        if (ctx->capabilities().threeDimensionalTextures) {
            auto vol = adopt(rhi->newTexture(QRhiTexture::R8, 16, 16, 16, 1, QRhiTexture::ThreeDimensional));
            QVERIFY(vol->create());
        }
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void shaderLoading()
    {
        auto good = loadShader(":/shaders/triangle.vert.qsb");
        QVERIFY(good.ok());
        QVERIFY(good.value().isValid());
        auto missing = loadShader(":/shaders/nope.qsb");
        QVERIFY(!missing);
        QCOMPARE(missing.error().code, ErrorCode::ShaderError);
    }

    void offscreenTriangleAndReadback()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        QRhi* rhi = ctx->rhi();
        const QSize size(64, 64);
        auto targetResult = OffscreenTarget::create(*ctx, size);
        QVERIFY2(targetResult.ok(), "offscreen target");
        auto target = std::move(targetResult).value();

        // Interleaved position(2) + colour(3); apex up in NDC (+y up).
        const float vertices[] = {
            0.0f, 0.8f, 1.f, 0.f, 0.f,
            -0.8f, -0.8f, 1.f, 0.f, 0.f,
            0.8f, -0.8f, 1.f, 0.f, 0.f,
        };
        auto vbuf = adopt(rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, sizeof(vertices)));
        QVERIFY(vbuf->create());
        auto ubuf = adopt(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 64));
        QVERIFY(ubuf->create());
        auto srb = adopt(rhi->newShaderResourceBindings());
        srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(
            0, QRhiShaderResourceBinding::VertexStage, ubuf.get())});
        QVERIFY(srb->create());

        auto vs = loadShader(":/shaders/triangle.vert.qsb");
        auto fs = loadShader(":/shaders/triangle.frag.qsb");
        QVERIFY(vs.ok() && fs.ok());

        auto pipeline = adopt(rhi->newGraphicsPipeline());
        pipeline->setShaderStages({{QRhiShaderStage::Vertex, vs.value()}, {QRhiShaderStage::Fragment, fs.value()}});
        QRhiVertexInputLayout layout;
        layout.setBindings({{5 * sizeof(float)}});
        layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0},
                              {0, 1, QRhiVertexInputAttribute::Float3, 2 * sizeof(float)}});
        pipeline->setVertexInputLayout(layout);
        pipeline->setShaderResourceBindings(srb.get());
        pipeline->setRenderPassDescriptor(target->renderPassDescriptor());
        QVERIFY(pipeline->create());

        auto cbResult = ctx->beginOffscreenFrame();
        QVERIFY(cbResult.ok());
        QRhiCommandBuffer* cb = cbResult.value();

        QRhiResourceUpdateBatch* up = rhi->nextResourceUpdateBatch();
        up->uploadStaticBuffer(vbuf.get(), vertices);
        const QMatrix4x4 corr = ctx->clipSpaceCorrection();
        up->updateDynamicBuffer(ubuf.get(), 0, 64, corr.constData());

        cb->beginPass(target->clearTarget(), QColor(0, 0, 255), {1.0f, 0}, up);
        cb->setGraphicsPipeline(pipeline.get());
        cb->setViewport({0, 0, float(size.width()), float(size.height())});
        cb->setShaderResources();
        const QRhiCommandBuffer::VertexInput vin(vbuf.get(), 0);
        cb->setVertexInput(0, 1, &vin);
        cb->draw(3);

        QImage image;
        QRhiResourceUpdateBatch* rb = rhi->nextResourceUpdateBatch();
        target->enqueueReadback(rb, [&](QImage img) { image = std::move(img); });
        cb->endPass(rb);
        QVERIFY(ctx->endOffscreenFrame().ok());

        QVERIFY(!image.isNull());
        QCOMPARE(image.size(), size);
        // Centre-low is inside the triangle (red); top-left corner is background (blue).
        QCOMPARE(image.pixelColor(32, 48), QColor(255, 0, 0));
        QCOMPARE(image.pixelColor(2, 2), QColor(0, 0, 255));
        // Apex is up: near the top the triangle is narrow, near the bottom it is wide.
        QCOMPARE(image.pixelColor(10, 8), QColor(0, 0, 255));
        QCOMPARE(image.pixelColor(10, 56), QColor(255, 0, 0));
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void computePipelineDispatchAndReadback()
    {
        MVX_CONTEXT_OR_SKIP(ctx);
        QRhi* rhi = ctx->rhi();
        if (!ctx->capabilities().compute)
            QSKIP("compute not supported");
        auto cs = loadShader(":/shaders/fill.comp.qsb");
        QVERIFY(cs.ok());

        constexpr int count = 64;
        auto buf = adopt(rhi->newBuffer(QRhiBuffer::Static, QRhiBuffer::StorageBuffer, count * sizeof(quint32)));
        QVERIFY(buf->create());
        auto srb = adopt(rhi->newShaderResourceBindings());
        srb->setBindings({QRhiShaderResourceBinding::bufferLoadStore(
            0, QRhiShaderResourceBinding::ComputeStage, buf.get())});
        QVERIFY(srb->create());
        auto pipeline = adopt(rhi->newComputePipeline());
        pipeline->setShaderStage({QRhiShaderStage::Compute, cs.value()});
        pipeline->setShaderResourceBindings(srb.get());
        QVERIFY(pipeline->create());

        auto cbResult = ctx->beginOffscreenFrame();
        QVERIFY(cbResult.ok());
        QRhiCommandBuffer* cb = cbResult.value();
        cb->beginComputePass();
        cb->setComputePipeline(pipeline.get());
        cb->setShaderResources();
        cb->dispatch(1, 1, 1);
        QRhiReadbackResult rbResult;
        bool done = false;
        rbResult.completed = [&] { done = true; };
        QRhiResourceUpdateBatch* rb = rhi->nextResourceUpdateBatch();
        rb->readBackBuffer(buf.get(), 0, count * sizeof(quint32), &rbResult);
        cb->endComputePass(rb);
        QVERIFY(ctx->endOffscreenFrame().ok());

        QVERIFY(done);
        QCOMPARE(rbResult.data.size(), qsizetype(count * sizeof(quint32)));
        const auto* values = reinterpret_cast<const quint32*>(rbResult.data.constData());
        QCOMPARE(values[0], 0u);
        QCOMPARE(values[7], 14u);
        QCOMPARE(values[63], 126u);
        MVX_VERIFY_NO_VALIDATION_MESSAGES(ctx);
    }

    void borrowedContextIsNeverDestroyed()
    {
        MVX_CONTEXT_OR_SKIP(owner);
        {
            auto borrowed = GraphicsContext::borrow(owner->rhi(), test::testLog());
            QVERIFY(borrowed.ok());
            QVERIFY(!borrowed.value()->ownsDevice());
            QCOMPARE(borrowed.value()->rhi(), owner->rhi());
            QCOMPARE(borrowed.value()->capabilities().deviceName, owner->capabilities().deviceName);
        } // borrowed destroyed here
        // The owner's device must still be fully usable.
        auto buf = adopt(owner->rhi()->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, 256));
        QVERIFY(buf->create());
        QVERIFY(!GraphicsContext::borrow(nullptr).ok());
        MVX_VERIFY_NO_VALIDATION_MESSAGES(owner);
    }

    void twoContextsCoexist()
    {
        MVX_CONTEXT_OR_SKIP(a);
        MVX_CONTEXT_OR_SKIP(b);
        QVERIFY(a->rhi() != b->rhi());
    }
};

QTEST_MAIN(TstGraphics)
#include "tst_graphics.moc"
