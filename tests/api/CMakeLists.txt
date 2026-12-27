# Public API checks (see docs/api_stability.md):
#  * every public header compiles on its own (no hidden include-order dependencies), one OBJECT library per
#    module so a failure names the header;
#  * the include hygiene script: third-party headers appear only where the API intends them.

set(_mvx_api_modules
    annotation:Annotation core:Core csg:Csg engine:Engine geometry:Geometry glfw:Glfw graphics:Graphics
    imaging:Imaging imgui:ImGui medical:Medical picking:Picking qtquick:QtQuick rendering:Rendering scene:Scene
    segmentation:Segmentation volume:Volume)

foreach(_entry IN LISTS _mvx_api_modules)
    string(REPLACE ":" ";" _parts "${_entry}")
    list(GET _parts 0 _dir)
    list(GET _parts 1 _name)
    if(NOT TARGET MVX::${_name})
        continue()
    endif()
    file(GLOB_RECURSE _headers RELATIVE "${PROJECT_SOURCE_DIR}/include"
         "${PROJECT_SOURCE_DIR}/include/mvx/${_dir}/*.hpp")
    if(_dir STREQUAL "qtquick" AND NOT TARGET MVX::Segmentation)
        list(REMOVE_ITEM _headers mvx/qtquick/SegmentationViews.hpp) # not part of this configuration
    endif()
    set(_sources "")
    foreach(_h IN LISTS _headers)
        string(MAKE_C_IDENTIFIER "${_h}" _id)
        set(_tu "${CMAKE_CURRENT_BINARY_DIR}/header_checks/${_id}.cpp")
        file(GENERATE OUTPUT "${_tu}" CONTENT "// generated: ${_h} must compile on its own\n#include <${_h}>\n#include <${_h}>   // and be include-guarded\n")
        list(APPEND _sources "${_tu}")
    endforeach()
    if(_sources)
        add_library(mvx_api_check_${_dir} OBJECT ${_sources})
        target_link_libraries(mvx_api_check_${_dir} PRIVATE MVX::${_name} mvx_warnings)
        target_compile_features(mvx_api_check_${_dir} PRIVATE cxx_std_20)
    endif()
endforeach()

add_test(NAME api_header_hygiene
         COMMAND ${CMAKE_COMMAND} -DINCLUDE_DIR=${PROJECT_SOURCE_DIR}/include -P ${CMAKE_CURRENT_SOURCE_DIR}/check_includes.cmake)
set_tests_properties(api_header_hygiene PROPERTIES LABELS cpu)
