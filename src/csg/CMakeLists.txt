mvx_add_module(Csg
    SOURCES CsgModel.cpp CsgRenderer.cpp
    PUBLIC_LINK MVX::Rendering)

set(_sh "${PROJECT_SOURCE_DIR}/shaders/csg")
mvx_add_shaders(mvx_csg ID csg
    BASE "${_sh}"
    FILES csg_collect.vert csg_collect.frag csg_resolve.vert csg_resolve.frag)
