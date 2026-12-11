# The consumer extension code is a small static library so the example program
# and the integration tests can share it.
add_library(mvx_consumer_extension STATIC Consumer.cpp)
target_link_libraries(mvx_consumer_extension PUBLIC MVX::Engine PRIVATE mvx_warnings)
target_include_directories(mvx_consumer_extension PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
qt_add_shaders(mvx_consumer_extension "consumer_shaders"
    NOGLSL NOHLSL NOMSL
    PREFIX "/consumer/shaders"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/shaders/landmark.vert" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/landmark.frag")

if(MVX_BUILD_EXAMPLES)
    add_executable(mvx_example_custom_extension main.cpp)
    target_link_libraries(mvx_example_custom_extension PRIVATE mvx_consumer_extension mvx_warnings)
endif()
