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
        PickCoordinates.cpp
        PickSupport.cpp
        OitTargets.cpp
        ABufferTargets.cpp
        PeelTargets.cpp
        OpaqueDepth.cpp
    PUBLIC_LINK MVX::Scene MVX::Geometry MVX::Graphics)

# Built-in shaders: GLSL -> SPIR-V (glslc), embedded in the library and registered by name
# ("mesh.vert", ...). See cmake/MVXShaders.cmake.
set(_sh "${PROJECT_SOURCE_DIR}/shaders/mesh")
mvx_add_shaders(mvx_rendering ID rendering
    BASE "${_sh}"
    FILES mesh.vert mesh.frag pick.vert pick.frag oit_composite.vert oit_composite.frag peel_composite.frag abuffer_resolve.frag
          depth_copy.frag depth_copy_ms.frag)

# The same fragment shader compiled for the weighted blended OIT targets ...
mvx_add_shaders(mvx_rendering ID rendering_oit
    BASE "${_sh}"
    DEFINES MVX_OIT=1
    OUTPUT mesh_oit.frag
    FILES mesh.frag)

# ... and for depth-peeling layers (extra depth inputs).
mvx_add_shaders(mvx_rendering ID rendering_peel
    BASE "${_sh}"
    DEFINES MVX_PEEL=1
    OUTPUT mesh_peel.frag
    FILES mesh.frag)

# ... and for the A-buffer (appends to the per-pixel fragment lists, no colour output).
mvx_add_shaders(mvx_rendering ID rendering_abuffer
    BASE "${_sh}"
    DEFINES MVX_ABUFFER=1
    OUTPUT mesh_abuffer.frag
    FILES mesh.frag)
