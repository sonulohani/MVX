mvx_add_test(tst_graphics GPU SOURCES tst_graphics.cpp LINK MVX::Graphics Vulkan::Vulkan)
target_include_directories(tst_graphics PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
set(_sh "${PROJECT_SOURCE_DIR}/shaders/triangle")
mvx_add_shaders(tst_graphics ID graphics_test
    BASE "${_sh}"
    FILES triangle.vert triangle.frag fill.comp)
