# Public header hygiene. Run with: cmake -DINCLUDE_DIR=<repo>/include -P check_includes.cmake
#
# Rules (docs/api_stability.md):
#   * <vulkan/...> and <entt/...> appear only in */detail/* headers and graphics/rhi/Native.hpp
#     (ADR-0003: generic signatures use MVX types only);
#   * Qt headers appear only in mvx/qtquick, GLFW only in mvx/glfw (and mvx/imgui, which bridges it),
#     Dear ImGui only in mvx/imgui;
#   * no header includes a private (src/) header or a file outside mvx/.
file(GLOB_RECURSE headers "${INCLUDE_DIR}/mvx/*.hpp")
set(failures "")
foreach(h IN LISTS headers)
    file(RELATIVE_PATH rel "${INCLUDE_DIR}" "${h}")
    file(STRINGS "${h}" lines REGEX "^[ \t]*#[ \t]*include")
    foreach(line IN LISTS lines)
        if(line MATCHES "<(vulkan|entt)/" AND NOT rel MATCHES "/detail/" AND NOT rel STREQUAL "mvx/graphics/rhi/Native.hpp")
            list(APPEND failures "${rel}: third-party include outside detail/: ${line}")
        endif()
        if(line MATCHES "<Q[A-Za-z0-9_]+>|<Qt[A-Za-z0-9_]+/" AND NOT rel MATCHES "^mvx/qtquick/")
            list(APPEND failures "${rel}: Qt include outside mvx/qtquick: ${line}")
        endif()
        if(line MATCHES "<GLFW/" AND NOT rel MATCHES "^mvx/(glfw|imgui)/")
            list(APPEND failures "${rel}: GLFW include outside mvx/glfw: ${line}")
        endif()
        if(line MATCHES "<imgui" AND NOT rel MATCHES "^mvx/imgui/")
            list(APPEND failures "${rel}: Dear ImGui include outside mvx/imgui: ${line}")
        endif()
        if(line MATCHES "\"[^\"]*\"")   # quoted includes must stay inside the header's own tree
            string(REGEX MATCH "\"([^\"]*)\"" _ "${line}")
            if(CMAKE_MATCH_1 MATCHES "\\.\\./|^src/")
                list(APPEND failures "${rel}: include escapes the public tree: ${line}")
            endif()
        endif()
    endforeach()
endforeach()
list(LENGTH headers n)
if(failures)
    list(JOIN failures "\n  " msg)
    message(FATAL_ERROR "Public header hygiene violations:\n  ${msg}")
endif()
message(STATUS "checked ${n} public headers: ok")
