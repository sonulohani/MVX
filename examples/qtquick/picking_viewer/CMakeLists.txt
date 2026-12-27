qt_add_executable(mvx_example_picking_viewer main.cpp)
qt_add_resources(mvx_example_picking_viewer "picking_viewer_qml"
    PREFIX "/pickingviewer" FILES viewer.qml)
target_link_libraries(mvx_example_picking_viewer PRIVATE MVX::QtQuick mvx_warnings)
