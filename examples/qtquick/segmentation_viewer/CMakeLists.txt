qt_add_executable(mvx_example_segmentation_viewer main.cpp)
qt_add_resources(mvx_example_segmentation_viewer "segmentation_viewer_qml"
    PREFIX "/segmentationviewer" FILES viewer.qml)
target_link_libraries(mvx_example_segmentation_viewer PRIVATE MVX::QtQuick mvx_warnings)
