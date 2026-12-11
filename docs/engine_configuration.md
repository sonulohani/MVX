# Engine configuration

```mermaid
classDiagram
    class EngineConfig { +graphics GraphicsConfig  +rendering RenderConfig  +resources ResourceConfig  +validate() Result }
    class GraphicsConfig { +backend  +validationEnabled  +adapterIndex  +debugMarkers }
    class RenderConfig { +sampleCount  +colorFormat  +depthFormat  +clearColor }
    class ResourceConfig { +gpuMemoryBudget }
    class EngineBuilder {
      +setConfig()
      +setLogger()
      +setMeshProvider()
      +useExternalContext(QRhi*)
      +addRenderer~T~()
      +addExtractor~Component, Item~()
      +setRenderGraph()
      +build() Result~unique_ptr~Engine~~
    }
    EngineConfig *-- GraphicsConfig
    EngineConfig *-- RenderConfig
    EngineConfig *-- ResourceConfig
    EngineBuilder ..> EngineConfig
```

## Configuration scopes

| Scope | Where | Mutable after build? |
|---|---|---|
| Initialization | `EngineConfig::graphics`, `resources`, renderer set | No (device-level choices) |
| Runtime | `Engine::setRenderGraph` (the mesh provider is fixed at build time via `EngineBuilder::setMeshProvider`) | Yes, on the render-owning thread |
| Per view | `RenderView` (camera, viewport, layer mask, clear colour override) | Per call |
| Per frame | `FrameInfo` (frame index, time, user data) | Per call |

`EngineConfig::validate()` returns a `Result` with a precise message
(`sampleCount` must be 1 until MSAA resolve lands, budget non-zero, unsupported
backend, ...). `EngineBuilder::build()` validates, then initializes the graphics
context, then initializes renderers; any failure is returned as an `Error`, not
thrown, and the half-built engine is destroyed cleanly.

## Instances, not singletons

An `Engine` owns its renderer registry, extractor registry, caches and
(optionally) its `GraphicsContext`. Nothing is global, so multiple engines can
coexist (the integration test creates two). Process-wide Qt state
(`QGuiApplication`, one `QVulkanInstance` per engine) is the only shared thing.

## Dependency injection

Injected through the builder: logger (`ILogger`), mesh provider
(`IMeshProvider`), renderers (typed factory, instance, or factory callable
receiving a `RendererFactoryContext`), extractors, render graph, external
`QRhi`. Defaults are supplied for logger (null), mesh provider (an internal
`MeshLibrary`, retrievable via `Engine::meshLibrary()`), render graph (default
pipeline) and renderers (**none**: `MeshRenderer` must be added explicitly, as
the brief's example shows).
