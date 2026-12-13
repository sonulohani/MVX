# Renderer architecture

## Interfaces

The brief proposes one four-method `IRenderer`. Evaluated against "do not
require functionality a renderer does not need": the interface is kept as a
single class but **all methods except `render` have default no-op
implementations**, and device-loss handling is folded into
`releaseResources` (called on device loss/shutdown, followed by
`initialize` again after recreation).

```cpp
class IRenderer {
public:
    virtual ~IRenderer() = default;
    virtual RendererTraits traits() const = 0;                // id, name
    virtual void initialize(GraphicsContext&) {}
    virtual void prepare(const RenderScene&, FramePrepareContext&) {}
    virtual void render(RenderContext&, const RenderQueue&) = 0;
    virtual void releaseResources(GraphicsContext&) {}
};
```

A separate `IRenderPass` handles pipeline stages; a renderer draws *things*, a
pass decides *when* and into *what*.

## Lifecycle

```mermaid
sequenceDiagram
    participant B as EngineBuilder
    participant E as Engine
    participant R as IRenderer
    participant Q as RenderQueue
    participant P as IRenderPass
    B->>E: addRenderer<T>()
    E->>R: construct (factory / instance / DI)
    E->>R: initialize(GraphicsContext)
    loop every frame
      E->>R: prepare(RenderScene, FramePrepareContext)
      R->>Q: submit(category, sortKey, payload)
      E->>Q: sort
      P->>E: ctx.drawQueue(category)
      E->>R: render(RenderContext, queue slice of R)
    end
    E->>R: releaseResources() (shutdown / device loss)
```

## Selection rules (no ambiguity)

1. A renderer consumes **a data kind** from the `RenderScene`: the built-in
   `MeshItem`s, or an application-extracted custom item type. There is no
   central switch.
2. `MeshRenderer` consumes `MeshItem`s whose `renderer` field is unset **or**
   equals its own `RendererId`. `RendererOverrideComponent{id}` on an entity
   redirects its mesh to another renderer. So exactly one renderer draws a
   given mesh item.
3. Several renderers may *intentionally* draw the same entity when the entity
   carries several data kinds (e.g. a mesh plus an application component
   extracted to its own item type). That is explicit composition, not overlap.
4. Within a queue, items from different renderers are interleaved by sort key;
   each renderer receives only its own entries, in queue order. Renderers with
   equal `priority` are invoked in registration order.
5. Two renderers registering the same `RendererId` is a build-time error.

## Queues

`RenderQueue` is a flat array of `{sortKey (uint64), rendererIndex, payload}`;
sorting is a plain radix/`std::sort` over the key. Standard categories:
`Opaque`, `Transparent`, `Overlay`, `Picking`, `Volume`, plus
`RenderCategory::custom(n)`. Key layout for the opaque category:
`[layer:8 | priority:8 | pipeline:16 | material:16 | depth:16]`, front-to-back;
transparent sorts back-to-front on depth after layer/priority. The key
builders are public helpers so custom renderers can reuse them. Translucent renderers submit through
`FramePrepareContext::submitTranslucent()` and read `RenderContext::translucentRange()` so they interleave with
meshes in every transparency mode ([unified_transparency.md](unified_transparency.md)); `categories::Slab` and
`Annotation` are the extra categories, and `IRenderer::finishFrame()` runs after all passes.

## Views

`RenderView` = camera data (view/projection, double → float), viewport,
layer mask, target description. Several views can be rendered from one
snapshot; GPU meshes live in the engine-owned `GpuMeshCache` and are shared by
all views.
