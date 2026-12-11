mvx_add_module(Volume
    SOURCES TransferFunction.cpp VolumeItem.cpp VolumeRenderer.cpp
    PUBLIC_LINK MVX::Rendering MVX::Imaging)

set(_sh "${PROJECT_SOURCE_DIR}/shaders/volume")
qt_add_shaders(mvx_volume "mvx_volume_shaders"
    NOGLSL NOHLSL NOMSL
    PREFIX "/mvx/shaders"
    BASE "${_sh}"
    FILES "${_sh}/volume.vert" "${_sh}/volume.frag")
