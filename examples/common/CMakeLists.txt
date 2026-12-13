# Toolkit-independent helpers shared by the native and the Qt Quick examples (surgical-planning demo data).
add_library(mvx_example_kneeplan STATIC KneePlan.cpp KneePlan.hpp)
target_include_directories(mvx_example_kneeplan PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mvx_example_kneeplan PUBLIC MVX::Annotation MVX::Geometry MVX::Core PRIVATE mvx_warnings)
