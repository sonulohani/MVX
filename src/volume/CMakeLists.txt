mvx_add_module(Volume
    SOURCES TransferFunction.cpp VolumeItem.cpp VolumeRenderer.cpp LineOverlay.cpp MprViews.cpp
            BrickStreamer.cpp StreamedVolume.cpp StreamingVolumeRenderer.cpp
    PUBLIC_LINK MVX::Rendering MVX::Imaging)

set(_sh "${PROJECT_SOURCE_DIR}/shaders/volume")
qt_add_shaders(mvx_volume "mvx_volume_shaders"
    NOGLSL NOHLSL NOMSL
    PREFIX "/mvx/shaders"
    BASE "${_sh}"
    FILES "${_sh}/volume.vert" "${_sh}/volume.frag" "${_sh}/line.vert" "${_sh}/line.frag"
          "${_sh}/streamed_volume.vert" "${_sh}/streamed_volume.frag")
