add_executable(mvx_example_triangle main.cpp)
target_link_libraries(mvx_example_triangle PRIVATE MVX::Graphics mvx_warnings)
mvx_add_shaders(mvx_example_triangle ID triangle_example
    BASE "${PROJECT_SOURCE_DIR}/shaders/triangle"
    FILES triangle.vert triangle.frag)
