qt_add_executable(mvx_example_csg_viewer main.cpp)
qt_add_resources(mvx_example_csg_viewer "csg_viewer_qml"
    PREFIX "/csgviewer" FILES viewer.qml)
target_link_libraries(mvx_example_csg_viewer PRIVATE MVX::QtQuick mvx_warnings)
