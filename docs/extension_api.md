# Extension API

An application extends MVX without touching its sources at three levels. The
working reference is [examples/custom_extension](../examples/custom_extension)
and its automated twin `tests/integration/tst_custom_extension.cpp`, which are
built as a *separate consumer* of the public interfaces.

## Level 1 – component + extractor + renderer

```cpp
struct LandmarkComponent { mvx::Vec3 position; float radius = 2.f; };   // app data
struct LandmarkItem      { mvx::Entity entity; mvx::Mat4f world; float radius; }; // render data

builder.addExtractor<LandmarkComponent, LandmarkItem>(
    [](const mvx::ExtractContext& ctx, mvx::Entity e, const LandmarkComponent& c) {
        return LandmarkItem{e, ctx.world(), c.radius};
    });
builder.addRenderer<LandmarkRenderer>();            // consumes LandmarkItem
```

* Extractors run on the scene-owning thread and fill
  `SceneRenderData::items<LandmarkItem>()`; hidden entities are skipped
  automatically.
* The renderer reads `scene.items<LandmarkItem>()` in `prepare`, submits queue
  entries, and records draw calls in `render`.

## Level 2 – custom render pass

```cpp
class OverlayPass final : public mvx::IRenderPass {
    void setup(mvx::RenderGraphBuilder& b) override { b.readWrite(m_color); b.read(m_depth); }
    void execute(mvx::RenderPassContext& c) override {
        auto pass = c.beginRenderPass(m_color, m_depth, mvx::LoadOp::Load);
        c.drawQueue(mvx::RenderCategory::Overlay);
    }
};
mvx::RenderGraph g; auto color = g.viewColor(), depth = g.viewDepth();
g.addPass<mvx::OpaquePass>(color, depth);
g.addPass<OverlayPass>(color, depth);       // ordered after OpaquePass by resource deps
engine->setRenderGraph(std::move(g));
```

## Level 3 – native Vulkan

Optional, see [vulkan_interoperability.md](vulkan_interoperability.md).
Planned behind `MVX_ENABLE_NATIVE_VULKAN_INTEROP`; not built in this iteration.

## Rules for extension authors

* Do not hold references to the `Scene` in renderers/passes; consume the
  snapshot only.
* Create GPU resources in `initialize`/`prepare` (render-owning thread), not in
  extractors.
* Release GPU resources in `releaseResources`; it is called before the graphics
  context goes away or is recreated.
* Built-in `MeshRenderer`/`OpaquePass` use only the interfaces shown here.

## Picking

A renderer makes what it draws pickable by overriding `IRenderer::pickHits` (and `pickTargets`,
`pickMemoryBytes`); see [picking_system.md](picking_system.md#custom-renderers) and `examples/custom_extension`.
