qt_add_executable(mvx_example_abuffer_viewer main.cpp ABufferController.cpp ABufferController.hpp)
set_target_properties(mvx_example_abuffer_viewer PROPERTIES AUTOMOC ON)
qt_add_resources(mvx_example_abuffer_viewer "abuffer_viewer_qml"
    PREFIX "/abufferviewer" FILES viewer.qml)
target_link_libraries(mvx_example_abuffer_viewer PRIVATE MVX::QtQuick mvx_warnings)
