# Benchmarks (MVX_BUILD_BENCHMARKS=ON). Qt-free; they need a Vulkan device and use the example assets.
add_executable(mvx_bench main.cpp)
target_compile_definitions(mvx_bench PRIVATE
    MVX_BENCH_ASSETS_DIR="${PROJECT_SOURCE_DIR}/examples/assets")
target_link_libraries(mvx_bench PRIVATE MVX::Engine MVX::Imaging MVX::Volume MVX::Csg MVX::Picking mvx_warnings)
