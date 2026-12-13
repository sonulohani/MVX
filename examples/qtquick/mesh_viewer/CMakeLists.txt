qt_add_executable(mvx_example_mesh_viewer main.cpp)
qt_add_resources(mvx_example_mesh_viewer "mesh_viewer_qml"
    PREFIX "/meshviewer" FILES viewer.qml)
target_compile_definitions(mvx_example_mesh_viewer PRIVATE
    MVX_EXAMPLE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../assets")
target_link_libraries(mvx_example_mesh_viewer PRIVATE MVX::QtQuick mvx_warnings)
