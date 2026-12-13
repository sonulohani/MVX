qt_add_executable(mvx_example_transparency_viewer main.cpp SceneController.cpp SceneController.hpp)
set_target_properties(mvx_example_transparency_viewer PROPERTIES AUTOMOC ON)
qt_add_resources(mvx_example_transparency_viewer "transparency_viewer_qml"
    PREFIX "/transparencyviewer" FILES viewer.qml)
target_link_libraries(mvx_example_transparency_viewer PRIVATE MVX::QtQuick MVX::Volume MVX::Imaging mvx_warnings)
