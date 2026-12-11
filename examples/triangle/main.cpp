// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Phase 1 demo: Vulkan-backed QRhi, shader loading, offscreen frame, readback.
// Usage: mvx_example_triangle [output.png]

#include <QGuiApplication>
#include <QImage>

#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/graphics/ShaderLoader.hpp>

#include <cstdio>

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    const QString outPath = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("triangle.png");

    mvx::GraphicsConfig config;
    config.validationEnabled = true;
    auto log = mvx::Log(std::make_shared<mvx::StderrLogger>(mvx::LogLevel::Info), "triangle");

    auto ctxResult = mvx::GraphicsContext::createOwned(config, log);
    if (!ctxResult) {
        std::fprintf(stderr, "graphics init failed: %s\n", ctxResult.error().message.c_str());
        return 1;
    }
    auto& ctx = *ctxResult.value();
    QRhi* rhi = ctx.rhi();

    const QSize size(512, 512);
    auto target = mvx::OffscreenTarget::create(ctx, size);
    auto vs = mvx::loadShader(":/shaders/triangle.vert.qsb");
    auto fs = mvx::loadShader(":/shaders/triangle.frag.qsb");
    if (!target || !vs || !fs) {
        std::fprintf(stderr, "resource setup failed\n");
        return 1;
    }

    const float vertices[] = {
        0.0f, 0.8f, 1.f, 0.2f, 0.2f,
        -0.8f, -0.8f, 0.2f, 1.f, 0.2f,
        0.8f, -0.8f, 0.2f, 0.2f, 1.f,
    };
    auto vbuf = mvx::adopt(rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, sizeof(vertices)));
    vbuf->create();
    auto ubuf = mvx::adopt(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 64));
    ubuf->create();
    auto srb = mvx::adopt(rhi->newShaderResourceBindings());
    srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, ubuf.get())});
    srb->create();

    auto pipeline = mvx::adopt(rhi->newGraphicsPipeline());
    pipeline->setShaderStages({{QRhiShaderStage::Vertex, vs.value()}, {QRhiShaderStage::Fragment, fs.value()}});
    QRhiVertexInputLayout layout;
    layout.setBindings({{5 * sizeof(float)}});
    layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0},
                          {0, 1, QRhiVertexInputAttribute::Float3, 2 * sizeof(float)}});
    pipeline->setVertexInputLayout(layout);
    pipeline->setShaderResourceBindings(srb.get());
    pipeline->setRenderPassDescriptor(target.value()->renderPassDescriptor());
    if (!pipeline->create()) {
        std::fprintf(stderr, "pipeline creation failed\n");
        return 1;
    }

    auto cb = ctx.beginOffscreenFrame();
    if (!cb) {
        std::fprintf(stderr, "%s\n", cb.error().message.c_str());
        return 1;
    }
    auto* up = rhi->nextResourceUpdateBatch();
    up->uploadStaticBuffer(vbuf.get(), vertices);
    up->updateDynamicBuffer(ubuf.get(), 0, 64, ctx.clipSpaceCorrection().constData());

    cb.value()->beginPass(target.value()->clearTarget(), QColor(20, 24, 32), {1.0f, 0}, up);
    cb.value()->setGraphicsPipeline(pipeline.get());
    cb.value()->setViewport({0, 0, float(size.width()), float(size.height())});
    cb.value()->setShaderResources();
    const QRhiCommandBuffer::VertexInput vin(vbuf.get(), 0);
    cb.value()->setVertexInput(0, 1, &vin);
    cb.value()->draw(3);

    QImage image;
    auto* rb = rhi->nextResourceUpdateBatch();
    target.value()->enqueueReadback(rb, [&](QImage img) { image = std::move(img); });
    cb.value()->endPass(rb);
    if (!ctx.endOffscreenFrame()) {
        std::fprintf(stderr, "frame failed\n");
        return 1;
    }

    std::printf("rendered on '%s', %d validation messages\n", ctx.capabilities().deviceName.c_str(),
                int(ctx.validationMessageCount()));
    return image.save(outPath) ? 0 : 1;
}
