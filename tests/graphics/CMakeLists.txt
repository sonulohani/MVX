mvx_add_test(tst_graphics GPU SOURCES tst_graphics.cpp LINK MVX::Graphics)
target_include_directories(tst_graphics PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
set(_sh "${PROJECT_SOURCE_DIR}/shaders/triangle")
qt_add_shaders(tst_graphics "graphics_test_shaders"
    NOGLSL NOHLSL NOMSL
    PREFIX "/shaders"
    BASE "${_sh}"
    FILES "${_sh}/triangle.vert" "${_sh}/triangle.frag" "${_sh}/fill.comp")
