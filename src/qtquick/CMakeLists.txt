mvx_add_module(QtQuick
    SOURCES
        AnnotationViews.cpp CsgVisualizer.cpp OrbitCameraController.cpp MeshView.cpp Registration.cpp SceneWindow.cpp Session.cpp
        # Headers with Q_OBJECT, so AUTOMOC finds them.
        ${PROJECT_SOURCE_DIR}/include/mvx/qtquick/AnnotationViews.hpp
        ${PROJECT_SOURCE_DIR}/include/mvx/qtquick/CsgVisualizer.hpp
        ${PROJECT_SOURCE_DIR}/include/mvx/qtquick/OrbitCameraController.hpp
        ${PROJECT_SOURCE_DIR}/include/mvx/qtquick/MeshView.hpp
        ${PROJECT_SOURCE_DIR}/include/mvx/qtquick/SceneWindow.hpp
        ${PROJECT_SOURCE_DIR}/include/mvx/qtquick/Session.hpp
    PUBLIC_LINK MVX::Engine MVX::Picking MVX::Csg MVX::Annotation Qt6::Quick Qt6::Qml Qt6::Gui
    PRIVATE_LINK Qt6::GuiPrivate)
set_target_properties(mvx_qtquick PROPERTIES AUTOMOC ON)

# LabelVolume and SegmentationView, when segmentation is built.
if(TARGET mvx_segmentation)
    target_sources(mvx_qtquick PRIVATE SegmentationViews.cpp ${PROJECT_SOURCE_DIR}/include/mvx/qtquick/SegmentationViews.hpp)
    target_link_libraries(mvx_qtquick PUBLIC MVX::Segmentation)
    target_compile_definitions(mvx_qtquick PUBLIC MVX_QTQUICK_HAS_SEGMENTATION=1)
endif()
