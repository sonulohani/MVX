mvx_add_module(Csg
    SOURCES CsgModel.cpp CsgRenderer.cpp CsgPicker.cpp CsgPicking.cpp
    PUBLIC_LINK MVX::Rendering)

set(_sh "${PROJECT_SOURCE_DIR}/shaders/csg")
mvx_add_shaders(mvx_csg ID csg
    BASE "${_sh}"
    FILES csg_collect.vert csg_collect.frag csg_resolve.vert csg_resolve.frag
          csg_pick_collect.vert csg_pick_collect.frag csg_pick_resolve.frag)

# The resolve for the weighted blended OIT targets (two colour outputs), see docs/unified_transparency.md.
mvx_add_shaders(mvx_csg ID csg_oit
    BASE "${_sh}"
    DEFINES MVX_OIT=1
    OUTPUT csg_resolve_oit.frag
    FILES csg_resolve.frag)

# ... and for the A-buffer (each translucent surface is appended to the per-pixel fragment lists).
mvx_add_shaders(mvx_csg ID csg_abuffer
    BASE "${_sh}"
    DEFINES MVX_ABUFFER=1
    OUTPUT csg_resolve_abuffer.frag
    FILES csg_resolve.frag)
