# Render graph

The render graph is independent of the scene graph: it knows resources and
passes, not entities.

```mermaid
classDiagram
    class RenderGraph {
      +importTexture(name) ResourceId
      +createTexture(name, desc) ResourceId
      +viewColor() ResourceId
      +viewDepth() ResourceId
      +addPass~T~(args...) T&
      +addOrderConstraint(before, after)
      +compile() Result~CompiledRenderGraph~
    }
    class IRenderPass {
      <<interface>>
      +name() string_view
      +setup(RenderGraphBuilder&)
      +execute(RenderPassContext&)
      +isEnabled(const FrameInfo&) bool
    }
    class RenderGraphBuilder {
      +read(ResourceId)
      +write(ResourceId)
      +readWrite(ResourceId)
      +after(PassId)
    }
    class CompiledRenderGraph {
      +order() span~PassId~
      +lifetimes() span~ResourceLifetime~
      +toMermaid() string
    }
    RenderGraph o-- IRenderPass
    IRenderPass ..> RenderGraphBuilder
    RenderGraph ..> CompiledRenderGraph : compile
```

## Resources are typed, not string-keyed

`ResourceId` values are created on the graph *before* the passes, and are
handed to the passes (constructor arguments, as in `OpaquePass{color, depth}`).
Names exist only for diagnostics. Three kinds:

* **Imported** – supplied by the caller at execution (`viewColor()`,
  `viewDepth()`, anything from `importTexture`). Persistent, never created or
  destroyed by the graph.
* **Transient** – declared with a `TextureDesc`; allocated from a pool at first
  use and returned after last use. Aliasing is *not* done (QRhi cannot alias);
  lifetimes are computed so it can be added behind the same interface.
* **Persistent** – imported resources the application keeps across frames
  (history buffers, picking ID targets).

## Compilation (CPU only, no GPU needed)

1. Collect each pass's declared reads/writes via `setup`.
2. Build edges: for each resource, in registration order, `write → later read`
   (read-after-write), `read → later write` (write-after-read), `write → later
   write` (write-after-write). Same-resource writes therefore keep registration
   order; reads never float above the producer.
3. Add explicit `after()` / `addOrderConstraint` edges.
4. Kahn topological sort; ties are broken by registration order so the result
   is deterministic. A cycle yields `ErrorCode::GraphCycle` and names the
   passes involved.
5. Validate: every read resource must be imported/persistent or have a
   producer earlier in the order (`ErrorCode::UnresolvedResource`); declared
   transients must be used.
6. Lifetime analysis: first/last pass index per resource.

A graph is recompiled only when passes/constraints change (the compiled form is
cached by the engine). `CompiledRenderGraph::toMermaid()` produces the
dependency diagram for debugging.

## Execution

`RenderGraphExecutor::execute(compiled, bindings, frame)`:

* conditional passes: `isEnabled(frame)` is evaluated per frame; a disabled
  pass is skipped, and its writes are treated as not produced for validation
  purposes only at compile time (it must remain structurally valid).
* each pass gets a `RenderPassContext` with the command buffer, the resolved
  `QRhiTexture*` for each declared resource, and helpers
  (`beginRenderPass(colour, depth, LoadOp)`, queues, the frame resource-update
  batch).
* compute passes are ordinary `IRenderPass` instances that call
  `cb->beginComputePass`/`dispatch`; they declare buffer/texture
  reads/writes the same way.

## What the graph does not do

It does not emit barriers (QRhi does), does not alias memory, and does not
reorder passes that have no declared relation beyond registration order.

## Replacing the default pipeline

`Engine::setRenderGraph(RenderGraph)` replaces the graph; the
`DefaultPipeline::create()` helper is only a convenience that builds
`OpaquePass` on the view colour/depth. Applications can build any graph.
`addTranslucentPasses(graph, mode)` appends the passes of one transparency mode and
`addTranslucentPassesForAllModes(graph)` appends all (inactive ones are no-ops), as `makeCsgRenderGraph()` does.
Frame-end hooks run via `IRenderer::finishFrame()` after the graph executes.
