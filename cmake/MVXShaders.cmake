# mvx_add_shaders(<target> ID <id>
#     BASE <dir>
#     FILES <glsl files...>
#     [DEFINES <NAME[=VALUE]...>]
#     [DEPENDS <files...>]        # further included files
#     [OUTPUT <name>])
#
# Compiles GLSL (.vert/.frag/.comp) to SPIR-V with glslc and embeds the result in
# <target>. The shaders are registered by name (file name, e.g. "mesh.vert") when
# the generated function
#
#     namespace mvx::detail { void registerShaders_<id>(); }   // <build>/generated/mvx/detail/shaders_<id>.hpp
#
# is called; mvx::loadShader("mesh.vert") then finds them. No Qt is involved.
# OUTPUT renames the single input (used to build define variants of one source).

include_guard(GLOBAL)

find_package(Vulkan QUIET COMPONENTS glslc)
if(NOT TARGET Vulkan::glslc)
    find_program(MVX_GLSLC glslc HINTS $ENV{VULKAN_SDK}/bin)
else()
    get_target_property(MVX_GLSLC Vulkan::glslc IMPORTED_LOCATION)
endif()
if(NOT MVX_GLSLC)
    message(FATAL_ERROR "glslc (shaderc) is required to compile MVX's shaders. Install the Vulkan SDK or shaderc.")
endif()

set(MVX_EMBED_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/EmbedSpirv.cmake")
# GLSL snippets shared by the shaders of several modules (#include "abuffer.glsl", ...).
get_filename_component(MVX_SHADER_COMMON_DIR "${CMAKE_CURRENT_LIST_DIR}/../shaders/common" ABSOLUTE)

function(mvx_add_shaders target)
    cmake_parse_arguments(ARG "" "ID;BASE;OUTPUT" "FILES;DEFINES;DEPENDS" ${ARGN})
    if(NOT ARG_ID OR NOT ARG_FILES)
        message(FATAL_ERROR "mvx_add_shaders: ID and FILES are required")
    endif()
    if(NOT ARG_BASE)
        set(ARG_BASE "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()

    set(out_dir "${CMAKE_CURRENT_BINARY_DIR}/spirv_${ARG_ID}")
    set(define_args "")
    foreach(d IN LISTS ARG_DEFINES)
        list(APPEND define_args "-D${d}")
    endforeach()

    # Shared GLSL snippets (#include "x.glsl", GL_GOOGLE_include_directive) next to the shaders are dependencies.
    file(GLOB include_files CONFIGURE_DEPENDS "${ARG_BASE}/*.glsl" "${MVX_SHADER_COMMON_DIR}/*.glsl")

    set(spv_files "")
    set(names "")
    foreach(f IN LISTS ARG_FILES)
        get_filename_component(abs "${f}" ABSOLUTE BASE_DIR "${ARG_BASE}")
        if(ARG_OUTPUT)
            set(name "${ARG_OUTPUT}")
        else()
            get_filename_component(name "${abs}" NAME)
        endif()
        set(spv "${out_dir}/${name}.spv")
        add_custom_command(
            OUTPUT "${spv}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${out_dir}"
            COMMAND "${MVX_GLSLC}" --target-env=vulkan1.0 -O -I "${MVX_SHADER_COMMON_DIR}" ${define_args} "${abs}" -o "${spv}"
            DEPENDS "${abs}" ${include_files} ${ARG_DEPENDS}
            COMMENT "glslc ${name}"
            VERBATIM)
        list(APPEND spv_files "${spv}")
        list(APPEND names "${name}")
    endforeach()

    set(gen_cpp "${out_dir}/shaders_${ARG_ID}.cpp")
    set(gen_hpp "${CMAKE_BINARY_DIR}/generated/mvx/detail/shaders_${ARG_ID}.hpp")
    string(REPLACE ";" "|" names_arg "${names}")
    string(REPLACE ";" "|" spv_arg "${spv_files}")
    add_custom_command(
        OUTPUT "${gen_cpp}" "${gen_hpp}"
        COMMAND ${CMAKE_COMMAND} -DID=${ARG_ID} -DNAMES=${names_arg} -DSPV=${spv_arg}
                -DOUT_CPP=${gen_cpp} -DOUT_HPP=${gen_hpp} -P "${MVX_EMBED_SCRIPT}"
        DEPENDS ${spv_files} "${MVX_EMBED_SCRIPT}"
        COMMENT "Embedding SPIR-V (${ARG_ID})"
        VERBATIM)
    target_sources(${target} PRIVATE "${gen_cpp}")
    target_include_directories(${target} PRIVATE "${CMAKE_BINARY_DIR}/generated")
endfunction()
