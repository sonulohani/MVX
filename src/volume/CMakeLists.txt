mvx_add_module(Volume
    SOURCES TransferFunction.cpp VolumeItem.cpp VolumeRenderer.cpp LineOverlay.cpp MprViews.cpp
            BrickStreamer.cpp StreamedVolume.cpp StreamingVolumeRenderer.cpp
            VolumePicker.cpp
    PUBLIC_LINK MVX::Rendering MVX::Imaging)

set(_sh "${PROJECT_SOURCE_DIR}/shaders/volume")
mvx_add_shaders(mvx_volume ID volume
    BASE "${_sh}"
    FILES volume.vert volume.frag volume_pick.vert volume_pick.frag line.vert line.frag streamed_volume.vert streamed_volume.frag)

# The ray marchers for the weighted blended OIT targets (two colour outputs), see docs/unified_transparency.md.
mvx_add_shaders(mvx_volume ID volume_oit
    BASE "${_sh}"
    DEFINES MVX_OIT=1
    OUTPUT volume_oit.frag
    FILES volume.frag)
mvx_add_shaders(mvx_volume ID streamed_volume_oit
    BASE "${_sh}"
    DEFINES MVX_OIT=1
    OUTPUT streamed_volume_oit.frag
    FILES streamed_volume.frag)

# ... and for the A-buffer (appends to the per-pixel fragment lists, cut at the translucent surfaces).
mvx_add_shaders(mvx_volume ID volume_abuffer
    BASE "${_sh}"
    DEFINES MVX_ABUFFER=1
    OUTPUT volume_abuffer.frag
    FILES volume.frag)
mvx_add_shaders(mvx_volume ID streamed_volume_abuffer
    BASE "${_sh}"
    DEFINES MVX_ABUFFER=1
    OUTPUT streamed_volume_abuffer.frag
    FILES streamed_volume.frag)

mvx_add_shaders(mvx_volume ID volume_pick_streamed
    BASE "${_sh}"
    DEFINES MVX_STREAMED=1
    OUTPUT volume_pick_streamed.frag
    FILES volume_pick.frag)
