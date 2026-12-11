# Module dependencies

The specification lists eleven modules. Several are not independently useful
yet, so the first iteration keeps the *logical* separation (directories,
namespaces, CMake targets) but only builds the modules the vertical slice needs.
`QtQuick` is built optionally (`MVX_BUILD_QTQUICK`). `Imaging`, `Volume`, `Picking` and `Medical` are added in later
phases ([roadmap](implementation_roadmap.md)); no empty placeholder libraries
are created.

```mermaid
flowchart BT
    Core["MVX::Core<br/>handles, Result, logging, math"]
    Geometry["MVX::Geometry<br/>CPU meshes, providers"]
    Scene["MVX::Scene<br/>entities, hierarchy, transforms"]
    Graphics["MVX::Graphics<br/>QRhi context, GPU resources"]
    Rendering["MVX::Rendering<br/>extraction, renderers, render graph"]
    Engine["MVX::Engine<br/>builder, config, orchestration"]
    Imaging["MVX::Imaging (planned)"]
    Volume["MVX::Volume (planned)"]
    Picking["MVX::Picking (planned)"]
    Medical["MVX::Medical (planned)"]
    QtQuick["MVX::QtQuick (optional)"]

    Geometry --> Core
    Scene --> Core
    Graphics --> Core
    Rendering --> Scene
    Rendering --> Geometry
    Rendering --> Graphics
    Engine --> Rendering
    Imaging --> Core
    Volume --> Rendering
    Volume --> Imaging
    Picking --> Rendering
    Medical --> Volume
    Medical --> Picking
    QtQuick --> Engine
```

| Target | Public link dependencies | Third-party |
|---|---|---|
| `MVX::Core` | – | Qt6::Core (logging bridge only, private) |
| `MVX::Geometry` | Core | – |
| `MVX::Scene` | Core | EnTT (public, header-only, see [ADR-0002](adr/0002-entt-hybrid-ecs-scene-graph.md)) |
| `MVX::Graphics` | Core | Qt6::Gui, Qt6::GuiPrivate, Vulkan headers |
| `MVX::Rendering` | Scene, Geometry, Graphics | Qt6::ShaderTools (build time, `qsb`) |
| `MVX::Engine` | Rendering | – |

Notes:

* `Scene` and `Geometry` are siblings. `MeshComponent` only stores a
  `mvx::MeshHandle` (a `Core` type); the CPU data behind it is resolved through
  `IMeshProvider` (`Geometry`) at extraction/upload time. This keeps the scene
  free of geometry storage and keeps `Geometry` free of the scene.
* `Graphics` is the only module that includes `<rhi/qrhi.h>` besides
  `Rendering` (renderers/passes need `QRhiCommandBuffer`). Generic scene APIs
  never see QRhi.
* Circular dependencies are impossible by construction: every arrow above
  points to a target that is created earlier in
  [src/CMakeLists.txt](../src/CMakeLists.txt). A test (`tst_layering`) checks
  that `Scene` and `Geometry` headers do not include QRhi/Vulkan.
