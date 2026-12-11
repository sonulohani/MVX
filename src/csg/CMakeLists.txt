mvx_add_module(Csg
    SOURCES CsgModel.cpp CsgRenderer.cpp
    PUBLIC_LINK MVX::Rendering)

# Qt Quick-independent shaders: SPIR-V + reflection only, like the other modules.
set(_sh "${PROJECT_SOURCE_DIR}/shaders/csg")
qt_add_shaders(mvx_csg "mvx_csg_shaders"
    NOGLSL NOHLSL NOMSL
    PREFIX "/mvx/shaders"
    BASE "${_sh}"
    FILES "${_sh}/csg_collect.vert" "${_sh}/csg_collect.frag" "${_sh}/csg_resolve.vert" "${_sh}/csg_resolve.frag")
