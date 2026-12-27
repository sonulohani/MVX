mvx_add_module(Annotation
    SOURCES Colormap.cpp Font.cpp Extractors.cpp AnnotationRenderer.cpp ViewProjector.cpp TransformGizmo.cpp
            CrosshairSync.cpp SurfaceDistance.cpp AnnotationPicker.cpp
    PUBLIC_LINK MVX::Engine MVX::Rendering MVX::Geometry)

set(_sh "${PROJECT_SOURCE_DIR}/shaders/annotation")
mvx_add_shaders(mvx_annotation ID annotation
    BASE "${_sh}"
    FILES annotation_capsule.vert annotation_capsule.frag annotation_surface.vert annotation_surface.frag
          annotation_pick_capsule.vert annotation_pick_surface.vert annotation_pick.frag)
