// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

// Phase 1 demo: Vulkan device (no Qt, no window), shader loading, offscreen frame, readback.
// Usage: mvx_example_triangle [output.png]

#include <mvx/core/Image.hpp>
#include <mvx/graphics/GpuResources.hpp>
#include <mvx/graphics/GraphicsContext.hpp>
#include <mvx/graphics/OffscreenTarget.hpp>
#include <mvx/graphics/ShaderLoader.hpp>

#include <mvx/detail/shaders_triangle_example.hpp>

#include <cstdio>

int main(int argc, char** argv)
{
    const std::string outPath = argc > 1 ? argv[1] : "triangle.png";

    mvx::GraphicsConfig config;
    config.validationEnabled = true;
    auto log = mvx::Log(std::make_shared<mvx::StderrLogger>(mvx::LogLevel::Info), "triangle");

    auto ctxResult = mvx::GraphicsContext::createOwned(config, log);
    if (!ctxResult) {
        std::fprintf(stderr, "graphics init failed: %s\n", ctxResult.error().message.c_str());
        return 1;
    }
    auto& ctx = *ctxResult.value();
    mvx::rhi::Device* dev = ctx.rhi();

    mvx::detail::registerShaders_triangle_example();
    const mvx::Size size(512, 512);
    auto target = mvx::OffscreenTarget::create(ctx, size);
    auto vs = mvx::loadShader("triangle.vert");
    auto fs = mvx::loadShader("triangle.frag");
    if (!target || !vs || !fs) {
        std::fprintf(stderr, "resource setup failed\n");
        return 1;
    }

    const float vertices[] = {
        0.0f, 0.8f, 1.f, 0.2f, 0.2f,
        -0.8f, -0.8f, 0.2f, 1.f, 0.2f,
        0.8f, -0.8f, 0.2f, 0.2f, 1.f,
    };
    using namespace mvx::rhi;
    auto vbuf = mvx::adopt(dev->newBuffer(Buffer::Immutable, Buffer::VertexBuffer, sizeof(vertices)));
    if (!vbuf->create()) return 1;
    auto ubuf = mvx::adopt(dev->newBuffer(Buffer::Dynamic, Buffer::UniformBuffer, 64));
    if (!ubuf->create()) return 1;
    auto srb = mvx::adopt(dev->newShaderResourceBindings());
    srb->setBindings({ShaderResourceBinding::uniformBuffer(0, ShaderResourceBinding::VertexStage, ubuf.get())});
    if (!srb->create()) return 1;

    auto pipeline = mvx::adopt(dev->newGraphicsPipeline());
    pipeline->setShaderStages({{ShaderStage::Vertex, vs.value()}, {ShaderStage::Fragment, fs.value()}});
    VertexInputLayout layout;
    layout.setBindings({{5 * sizeof(float)}});
    layout.setAttributes({{0, 0, VertexInputAttribute::Float2, 0},
                          {0, 1, VertexInputAttribute::Float3, 2 * sizeof(float)}});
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
    auto* up = dev->nextResourceUpdateBatch();
    up->uploadStaticBuffer(vbuf.get(), vertices);
    up->updateDynamicBuffer(ubuf.get(), 0, 64, ctx.clipSpaceCorrection().m.data());

    cb.value()->beginPass(target.value()->clearTarget(), Color::fromRgb(20, 24, 32), {1.0f, 0}, up);
    cb.value()->setGraphicsPipeline(pipeline.get());
    cb.value()->setViewport({0, 0, float(size.width()), float(size.height())});
    cb.value()->setShaderResources();
    const CommandBuffer::VertexInput vin(vbuf.get(), 0);
    cb.value()->setVertexInput(0, 1, &vin);
    cb.value()->draw(3);

    mvx::Image image;
    auto* rb = dev->nextResourceUpdateBatch();
    target.value()->enqueueReadback(rb, [&](mvx::Image img) { image = std::move(img); });
    cb.value()->endPass(rb);
    if (!ctx.endOffscreenFrame()) {
        std::fprintf(stderr, "frame failed\n");
        return 1;
    }

    std::printf("rendered on '%s', %d validation messages\n", ctx.capabilities().deviceName.c_str(),
                int(ctx.validationMessageCount()));
    return image.savePng(outPath) ? 0 : 1;
}
