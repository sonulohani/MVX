// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <vector>

#include <mvx/engine/Engine.hpp>

namespace mvx {

/// Fluent construction of an Engine. Everything the application wants to
/// control is injected here; nothing is global.
///
///   auto engine = mvx::EngineBuilder{}
///       .setConfig(config)
///       .addRenderer<mvx::MeshRenderer>()
///       .addRenderer<MyCustomRenderer>()
///       .build();                       // Result<std::unique_ptr<Engine>>
class MVX_ENGINE_EXPORT EngineBuilder {
public:
    using RendererFactory = std::function<std::unique_ptr<IRenderer>(const RendererFactoryContext&)>;

    EngineBuilder& setConfig(EngineConfig config);
    EngineBuilder& setLogger(LoggerPtr logger);
    /// Replaces the default in-memory MeshLibrary.
    EngineBuilder& setMeshProvider(std::shared_ptr<IMeshProvider> provider);
    /// Model B: render with a Vulkan device owned by the host (never destroyed by MVX). Frames are
    /// recorded into the host's command buffers with Engine::renderHosted().
    EngineBuilder& useExternalContext(const rhi::NativeDeviceHandles& device);
    /// Replaces the default render pipeline (Opaque + Transparent).
    EngineBuilder& setRenderGraph(RenderGraph graph);

    /// Builds the engine as a further view of `resources`' device (see Engine::sharedResources()): same
    /// rhi::Device, GPU meshes, volume textures and memory accounting, own render state (targets, uniform
    /// buffers, picking, frame counters). The device lives until the last engine using it is gone. Takes
    /// precedence over useExternalContext(). Without setMeshProvider() the engine also adopts the mesh
    /// provider of the engine the resources came from (so handles mean the same in both and meshes are shared).
    EngineBuilder& useSharedResources(std::shared_ptr<SharedGpuResources> resources);
    /// Shorthand for useSharedResources(other.sharedResources()) that also adopts `other`'s mesh provider.
    EngineBuilder& shareResourcesWith(Engine& other);

    /// Typed factory: T is constructed from `const RendererFactoryContext&` if
    /// possible, otherwise default-constructed.
    template<class T>
    EngineBuilder& addRenderer()
    {
        return addRendererFactory([]([[maybe_unused]] const RendererFactoryContext& ctx) -> std::unique_ptr<IRenderer> {
            if constexpr (std::is_constructible_v<T, const RendererFactoryContext&>)
                return std::make_unique<T>(ctx);
            else
                return std::make_unique<T>();
        });
    }
    /// Explicit instance (used once; building twice from the same builder fails).
    EngineBuilder& addRenderer(std::unique_ptr<IRenderer> renderer);
    EngineBuilder& addRendererFactory(RendererFactory factory);

    /// Registers extraction of an application component into render-side data. By default the item of an
    /// entity the scene did not change is reused (ExtractMode::Incremental); pass ExtractMode::EveryExtraction
    /// when `fn` reads anything besides the entity itself.
    template<class Component, class Item, class Fn>
    EngineBuilder& addExtractor(Fn fn, ExtractMode mode = ExtractMode::Incremental)
    {
        m_extractorSetup.push_back(
            [fn = std::move(fn), mode](SceneExtractor& e) { e.registerExtractor<Component, Item>(fn, mode); });
        return *this;
    }

    /// Registers a whole-scene extractor: fn(const Scene&, SceneRenderData&).
    template<class Fn>
    EngineBuilder& addSceneExtractor(Fn fn)
    {
        m_extractorSetup.push_back([fn = std::move(fn)](SceneExtractor& e) { e.registerSceneExtractor(fn); });
        return *this;
    }

    /// Validates the configuration, creates/borrows the graphics context,
    /// instantiates and initializes renderers and compiles the render graph.
    [[nodiscard]] Result<std::unique_ptr<Engine>> build();

private:
    EngineConfig m_config;
    LoggerPtr m_logger;
    std::shared_ptr<IMeshProvider> m_meshProvider;
    std::optional<rhi::NativeDeviceHandles> m_externalDevice;
    std::shared_ptr<SharedGpuResources> m_sharedResources;
    std::shared_ptr<IMeshProvider> m_sharedProvider;
    MeshLibrary* m_sharedDefaultLibrary = nullptr;
    std::optional<RenderGraph> m_graph;
    std::vector<RendererFactory> m_rendererFactories;
    std::vector<std::function<void(SceneExtractor&)>> m_extractorSetup;
};

} // namespace mvx
