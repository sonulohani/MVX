qt_add_executable(mvx_example_annotations_viewer main.cpp KneeDemo.cpp KneeDemo.hpp)
set_target_properties(mvx_example_annotations_viewer PROPERTIES AUTOMOC ON)
qt_add_resources(mvx_example_annotations_viewer "annotations_viewer_qml"
    PREFIX "/annotations" FILES viewer.qml)
target_compile_definitions(mvx_example_annotations_viewer PRIVATE
    MVX_EXAMPLE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../assets")
target_link_libraries(mvx_example_annotations_viewer PRIVATE MVX::QtQuick mvx_example_kneeplan mvx_warnings)
