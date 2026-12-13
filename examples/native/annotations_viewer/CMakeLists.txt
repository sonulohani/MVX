add_executable(mvx_native_annotations_viewer main.cpp)
target_compile_definitions(mvx_native_annotations_viewer PRIVATE
    MVX_EXAMPLE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../assets")
target_link_libraries(mvx_native_annotations_viewer PRIVATE mvx_native_common mvx_example_kneeplan mvx_warnings)
