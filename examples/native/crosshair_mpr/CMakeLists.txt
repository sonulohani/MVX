add_executable(mvx_native_crosshair_mpr main.cpp)
target_compile_definitions(mvx_native_crosshair_mpr PRIVATE
    MVX_EXAMPLE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../assets")
target_link_libraries(mvx_native_crosshair_mpr PRIVATE mvx_native_common mvx_warnings)
