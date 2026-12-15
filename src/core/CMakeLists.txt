configure_file(${PROJECT_SOURCE_DIR}/include/mvx/core/Version.hpp.in
               ${CMAKE_BINARY_DIR}/generated/mvx/core/Version.hpp @ONLY)

mvx_add_module(Core
    SOURCES Math.cpp Diagnostics.cpp Image.cpp Profiler.cpp)
