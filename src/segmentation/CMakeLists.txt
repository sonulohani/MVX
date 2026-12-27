mvx_add_module(Segmentation
    SOURCES LabelVolume.cpp LabelTable.cpp LabelVolumeLibrary.cpp SegmentationPhantom.cpp
            SegmentationComponent.cpp SegmentationRenderer.cpp
    PUBLIC_LINK MVX::Rendering MVX::Imaging MVX::Volume)

set(_sh "${PROJECT_SOURCE_DIR}/shaders/segmentation")
set(_vol "${PROJECT_SOURCE_DIR}/shaders/volume")
# The vertex stage (the box of the label map) is the volume renderer's.
mvx_add_shaders(mvx_segmentation ID segmentation
    BASE "${_sh}"
    DEPENDS "${_vol}/volume_common.glsl"
    FILES segmentation.frag segmentation_pick.frag)
mvx_add_shaders(mvx_segmentation ID segmentation_vert
    BASE "${_vol}"
    OUTPUT segmentation.vert
    FILES volume.vert)
mvx_add_shaders(mvx_segmentation ID segmentation_pick_vert
    BASE "${_vol}"
    OUTPUT segmentation_pick.vert
    FILES volume_pick.vert)
mvx_add_shaders(mvx_segmentation ID segmentation_oit
    BASE "${_sh}"
    DEPENDS "${_vol}/volume_common.glsl"
    DEFINES MVX_OIT=1
    OUTPUT segmentation_oit.frag
    FILES segmentation.frag)
mvx_add_shaders(mvx_segmentation ID segmentation_abuffer
    BASE "${_sh}"
    DEPENDS "${_vol}/volume_common.glsl"
    DEFINES MVX_ABUFFER=1
    OUTPUT segmentation_abuffer.frag
    FILES segmentation.frag)
