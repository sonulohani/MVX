qt_add_executable(mvx_example_qtquick_viewer main.cpp)
qt_add_resources(mvx_example_qtquick_viewer "viewer_qml"
    PREFIX "/viewer" FILES viewer.qml)
target_link_libraries(mvx_example_qtquick_viewer PRIVATE MVX::QtQuick mvx_warnings)
