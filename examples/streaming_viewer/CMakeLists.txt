qt_add_executable(mvx_example_streaming_viewer main.cpp StreamingController.cpp StreamingController.hpp)
set_target_properties(mvx_example_streaming_viewer PROPERTIES AUTOMOC ON)
qt_add_resources(mvx_example_streaming_viewer "streaming_viewer_qml"
    PREFIX "/streamingviewer" FILES viewer.qml)
target_link_libraries(mvx_example_streaming_viewer PRIVATE MVX::QtQuick MVX::Volume MVX::Imaging mvx_warnings)
