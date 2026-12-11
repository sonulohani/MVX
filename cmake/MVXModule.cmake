# mvx_add_module(<Name>
#     SOURCES <files...>
#     [PUBLIC_LINK <targets...>] [PRIVATE_LINK <targets...>]
#     [PUBLIC_DEFS <defs...>])
#
# Creates library mvx_<lower> with alias MVX::<Name>, a generated export
# header <build>/generated/mvx/<lower>/Export.hpp (macro MVX_<UPPER>_EXPORT),
# include paths, warnings, and install/export rules.

add_library(mvx_warnings INTERFACE)
if(MSVC)
    target_compile_options(mvx_warnings INTERFACE /W4 /permissive- /utf-8 /Zc:__cplusplus /EHsc)
else()
    target_compile_options(mvx_warnings INTERFACE -Wall -Wextra -Wpedantic)
endif()

set(MVX_ALL_MODULES "" CACHE INTERNAL "")

function(mvx_add_module name)
    cmake_parse_arguments(ARG "" "" "SOURCES;PUBLIC_LINK;PRIVATE_LINK;PUBLIC_DEFS" ${ARGN})
    string(TOLOWER "${name}" lower)
    string(TOUPPER "${name}" upper)
    set(target mvx_${lower})

    add_library(${target} ${ARG_SOURCES})
    add_library(MVX::${name} ALIAS ${target})
    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME mvx_${lower}
        EXPORT_NAME ${name}
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR})
    target_compile_features(${target} PUBLIC cxx_std_20)
    if(MSVC AND BUILD_SHARED_LIBS)
        # Private STL members of exported classes are an accepted pattern here.
        target_compile_options(${target} PUBLIC /wd4251 /wd4275)
    endif()

    include(GenerateExportHeader)
    set(gen_dir "${CMAKE_BINARY_DIR}/generated")
    generate_export_header(${target}
        BASE_NAME MVX_${upper}
        EXPORT_MACRO_NAME MVX_${upper}_EXPORT
        EXPORT_FILE_NAME "${gen_dir}/mvx/${lower}/Export.hpp")
    if(NOT BUILD_SHARED_LIBS)
        target_compile_definitions(${target} PUBLIC MVX_${upper}_STATIC_DEFINE)
    endif()

    target_include_directories(${target}
        PUBLIC
            "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>"
            "$<BUILD_INTERFACE:${gen_dir}>"
            "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(${target}
        PUBLIC  ${ARG_PUBLIC_LINK}
        PRIVATE ${ARG_PRIVATE_LINK} mvx_warnings)
    if(ARG_PUBLIC_DEFS)
        target_compile_definitions(${target} PUBLIC ${ARG_PUBLIC_DEFS})
    endif()

    set(MVX_ALL_MODULES ${MVX_ALL_MODULES} ${name} CACHE INTERNAL "")
endfunction()

# mvx_add_test(<name> SOURCES <files...> [LINK <targets...>] [GPU])
function(mvx_add_test name)
    cmake_parse_arguments(ARG "GPU" "" "SOURCES;LINK" ${ARGN})
    add_executable(${name} ${ARG_SOURCES})
    target_link_libraries(${name} PRIVATE ${ARG_LINK} Qt6::Test mvx_warnings)
    target_compile_features(${name} PRIVATE cxx_std_20)
    set_target_properties(${name} PROPERTIES AUTOMOC ON)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    if(ARG_GPU)
        set_tests_properties(${name} PROPERTIES LABELS gpu)
    else()
        set_tests_properties(${name} PROPERTIES LABELS cpu)
    endif()
endfunction()
