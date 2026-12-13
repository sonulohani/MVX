qt_add_executable(mvx_example_shared_views main.cpp)
qt_add_resources(mvx_example_shared_views "shared_views_qml"
    PREFIX "/sharedviews" FILES viewer.qml)
target_compile_definitions(mvx_example_shared_views PRIVATE
    MVX_EXAMPLE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../assets")
target_link_libraries(mvx_example_shared_views PRIVATE MVX::QtQuick mvx_warnings)
