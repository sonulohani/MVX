add_executable(mvx_example_triangle main.cpp)
target_link_libraries(mvx_example_triangle PRIVATE MVX::Graphics mvx_warnings)
set(_sh "${PROJECT_SOURCE_DIR}/shaders/triangle")
qt_add_shaders(mvx_example_triangle "triangle_shaders"
    NOGLSL NOHLSL NOMSL
    PREFIX "/shaders"
    BASE "${_sh}"
    FILES "${_sh}/triangle.vert" "${_sh}/triangle.frag")
