mvx_add_module(Rendering
    SOURCES
        SceneExtractor.cpp
        RenderGraph.cpp
        RenderView.cpp
        GpuMeshCache.cpp
        Renderer.cpp
        RenderPassContext.cpp
        Passes.cpp
        MeshRenderer.cpp
        MeshPicker.cpp
        OitTargets.cpp
        PeelTargets.cpp
    PUBLIC_LINK MVX::Scene MVX::Geometry MVX::Graphics)

# Built-in shaders, embedded as Qt resources (":/mvx/shaders/...").
# Vulkan-first: SPIR-V + reflection only (see docs/qrhi_capabilities.md).
set(_sh "${PROJECT_SOURCE_DIR}/shaders/mesh")
qt_add_shaders(mvx_rendering "mvx_mesh_shaders"
    NOGLSL NOHLSL NOMSL
    PREFIX "/mvx/shaders"
    BASE "${_sh}"
    FILES "${_sh}/mesh.vert" "${_sh}/mesh.frag" "${_sh}/pick.vert" "${_sh}/pick.frag"
          "${_sh}/oit_composite.vert" "${_sh}/oit_composite.frag" "${_sh}/peel_composite.frag")

# The same fragment shader compiled for the weighted blended OIT targets.
qt_add_shaders(mvx_rendering "mvx_mesh_oit_shaders"
    NOGLSL NOHLSL NOMSL
    PREFIX "/mvx/shaders"
    BASE "${_sh}"
    DEFINES MVX_OIT=1
    OUTPUTS mesh_oit.frag.qsb
    FILES "${_sh}/mesh.frag")

# ... and for depth-peeling layers (extra depth inputs).
qt_add_shaders(mvx_rendering "mvx_mesh_peel_shaders"
    NOGLSL NOHLSL NOMSL
    PREFIX "/mvx/shaders"
    BASE "${_sh}"
    DEFINES MVX_PEEL=1
    OUTPUTS mesh_peel.frag.qsb
    FILES "${_sh}/mesh.frag")
