add_executable(mvx_example_volume_viewer main.cpp)
target_link_libraries(mvx_example_volume_viewer PRIVATE MVX::Volume MVX::Medical MVX::Engine mvx_warnings)
