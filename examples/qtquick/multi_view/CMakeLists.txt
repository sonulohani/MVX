qt_add_executable(mvx_example_multi_view main.cpp)
qt_add_resources(mvx_example_multi_view "multi_view_qml"
    PREFIX "/multiview" FILES viewer.qml)
target_compile_definitions(mvx_example_multi_view PRIVATE
    MVX_EXAMPLE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../assets")
target_link_libraries(mvx_example_multi_view PRIVATE MVX::QtQuick mvx_warnings)
