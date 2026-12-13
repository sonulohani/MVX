// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <mvx/engine/EngineBuilder.hpp>

#include <mvx/rendering/Passes.hpp>

namespace mvx {

EngineBuilder& EngineBuilder::setConfig(EngineConfig config)
{
    m_config = std::move(config);
    return *this;
}
EngineBuilder& EngineBuilder::setLogger(LoggerPtr logger)
{
    m_logger = std::move(logger);
    return *this;
}
EngineBuilder& EngineBuilder::setMeshProvider(std::shared_ptr<IMeshProvider> provider)
{
    m_meshProvider = std::move(provider);
    return *this;
}
EngineBuilder& EngineBuilder::useExternalContext(const rhi::NativeDeviceHandles& device)
{
    m_externalDevice = device;
    return *this;
}
EngineBuilder& EngineBuilder::setRenderGraph(RenderGraph graph)
{
    m_graph = std::move(graph);
    return *this;
}
EngineBuilder& EngineBuilder::addRenderer(std::unique_ptr<IRenderer> renderer)
{
    auto holder = std::make_shared<std::unique_ptr<IRenderer>>(std::move(renderer));
    return addRendererFactory([holder](const RendererFactoryContext&) { return std::move(*holder); });
}
EngineBuilder& EngineBuilder::addRendererFactory(RendererFactory factory)
{
    m_rendererFactories.push_back(std::move(factory));
    return *this;
}

Result<std::unique_ptr<Engine>> EngineBuilder::build()
{
    if (auto v = m_config.validate(); !v)
        return v.error();

    const Log log(m_logger, "engine");
    std::unique_ptr<Engine> engine(new Engine);
    engine->m_config = m_config;
    engine->m_log = log;

    // Graphics context: owned (Model A) or borrowed (Model B).
    if (m_externalDevice) {
        auto ctx = GraphicsContext::adopt(*m_externalDevice, log);
        if (!ctx)
            return ctx.error();
        engine->m_graphics = std::move(ctx).value();
    } else {
        auto ctx = GraphicsContext::createOwned(m_config.graphics, log);
        if (!ctx)
            return ctx.error();
        engine->m_graphics = std::move(ctx).value();
    }

    // Asset access.
    if (m_meshProvider) {
        engine->m_meshProvider = m_meshProvider;
    } else {
        auto lib = std::make_shared<MeshLibrary>();
        engine->m_defaultLibrary = lib.get();
        engine->m_meshProvider = std::move(lib);
    }
    engine->m_meshCache = std::make_unique<GpuMeshCache>(*engine->m_graphics, engine->m_meshProvider, log);
    engine->m_meshCache->setEvictionAge(m_config.resources.meshEvictionFrames);

    // Renderers.
    const RendererFactoryContext fctx{log, engine->m_meshProvider};
    for (auto& factory : m_rendererFactories) {
        auto renderer = factory(fctx);
        if (!renderer)
            return makeError(ErrorCode::InvalidArgument, "a renderer factory returned null (instance already consumed?)");
        if (auto r = engine->m_renderers.add(std::move(renderer)); !r)
            return r.error();
    }
    engine->m_renderers.initializeAll(*engine->m_graphics);

    for (auto& setup : m_extractorSetup)
        setup(engine->m_extractor);

    // Render graph.
    if (auto r = engine->setRenderGraph(m_graph ? std::move(*m_graph)
                                                  : engine->m_config.rendering.transparency == TransparencyMode::WeightedBlended
                                                        ? makeWeightedBlendedRenderGraph()
                                                    : engine->m_config.rendering.transparency == TransparencyMode::DepthPeeling
                                                        ? makeDepthPeelingRenderGraph()
                                                        : makeDefaultRenderGraph()); !r)
        return r.error();
    return engine;
}

} // namespace mvx
