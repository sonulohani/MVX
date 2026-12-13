# Native (GLFW, optionally Dear ImGui) examples. MVX_EXAMPLES_UI selects the UI toolkit:
#   IMGUI  control panel drawn with Dear ImGui (default)
#   GLFW   plain window, no widgets; examples are driven by keys
#   NONE   do not build the native examples
if(NOT DEFINED MVX_EXAMPLES_UI)
    set(MVX_EXAMPLES_UI "IMGUI" CACHE STRING "UI toolkit of the native examples: IMGUI, GLFW or NONE")
    set_property(CACHE MVX_EXAMPLES_UI PROPERTY STRINGS IMGUI GLFW NONE)
endif()

find_package(Vulkan REQUIRED)

add_library(mvx_native_common STATIC common/NativeApp.cpp common/NativeApp.hpp common/Ui.cpp common/Ui.hpp)
target_include_directories(mvx_native_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/common)
target_link_libraries(mvx_native_common PUBLIC MVX::Glfw MVX::Engine Vulkan::Vulkan glfw PRIVATE mvx_warnings)
foreach(_t Csg Volume Medical Imaging)
    if(TARGET MVX::${_t})
        target_link_libraries(mvx_native_common PUBLIC MVX::${_t})
    endif()
endforeach()
if(MVX_EXAMPLES_UI STREQUAL "IMGUI")
    target_compile_definitions(mvx_native_common PUBLIC MVX_EXAMPLES_UI_IMGUI=1)
    target_link_libraries(mvx_native_common PUBLIC MVX::ImGui)
endif()

# Each example: add_executable(mvx_native_<name> main.cpp)
#               target_link_libraries(... PRIVATE mvx_native_common mvx_warnings)
add_subdirectory(mesh_viewer)
foreach(_ex qtquick_viewer multi_view csg_viewer bone_picker nrrd_viewer streaming_viewer transparency_viewer shared_views)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${_ex}/CMakeLists.txt)
        add_subdirectory(${_ex})
    endif()
endforeach()
