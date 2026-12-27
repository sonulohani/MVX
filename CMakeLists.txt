cmake_minimum_required(VERSION 3.25)

if(NOT DEFINED BUILD_SHARED_LIBS)
    set(BUILD_SHARED_LIBS ON CACHE BOOL "Build MVX as shared libraries")
endif()

project(MVX
    VERSION 0.9.0
    DESCRIPTION "GPU-accelerated medical visualization engine"
    LANGUAGES CXX)

list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/cmake")

# ---------------------------------------------------------------- options --
option(MVX_BUILD_TESTS       "Build the test suites (they use Qt Test; MVX itself does not need Qt)" ON)
option(MVX_BUILD_EXAMPLES    "Build the examples"                 ON)
option(MVX_BUILD_BENCHMARKS  "Build the benchmarks (benchmarks/mvx_bench)" OFF)
option(MVX_ENABLE_VALIDATION "Allow requesting Vulkan validation" ON)
option(MVX_FETCH_DEPENDENCIES
       "Download missing dependencies (EnTT) with FetchContent" OFF)
option(MVX_INSTALL           "Generate install/export rules"
       ${PROJECT_IS_TOP_LEVEL})

# Vulkan is the only backend and MVX does not depend on Qt. Qt Quick support is an optional
# integration module; GLFW support and the Dear ImGui helpers are optional too.
option(MVX_BUILD_QTQUICK     "Build MVX::QtQuick (Qt Quick integration; needs Qt Quick)" OFF)
option(MVX_BUILD_GLFW        "Build MVX::Glfw (window + swap chain + input helpers on top of GLFW)" OFF)
option(MVX_BUILD_IMGUI       "Build MVX::ImGui (helpers to show MVX views inside Dear ImGui)" OFF)
option(MVX_BUILD_IMAGING     "Build MVX::Imaging (image volumes, coordinate frames, CPU only)" ON)
option(MVX_BUILD_VOLUME      "Build MVX::Volume (GPU volume rendering; needs Imaging)"         ON)
option(MVX_BUILD_PICKING     "Build MVX::Picking (asynchronous picking requests on top of the engine)" ON)
option(MVX_BUILD_SEGMENTATION "Build MVX::Segmentation (label maps: rendering and picking; needs Volume)" ON)
option(MVX_BUILD_MEDICAL     "Build MVX::Medical (measurements; needs Imaging)"               ON)
option(MVX_BUILD_ANNOTATION  "Build MVX::Annotation (points, lines, planes, text, gizmos... for surgical screens)" ON)
option(MVX_ENABLE_NATIVE_VULKAN_INTEROP "Native Vulkan interop (not implemented yet)" OFF)
option(MVX_ENABLE_DICOM      "Build the DICOM series loader into MVX::Imaging (no dependencies)" ON)
option(MVX_ENABLE_NIFTI      "Build the NIfTI loader into MVX::Imaging (no dependencies)"       ON)

# Examples: Qt Quick examples (examples/qtquick) are built with MVX_BUILD_QTQUICK. The Qt-free windowed
# examples (examples/native) use the UI toolkit chosen here:
#   IMGUI  GLFW window + Dear ImGui controls   (default)
#   GLFW   GLFW window only (mouse orbit, keyboard shortcuts)
#   NONE   skip the windowed examples
set(MVX_EXAMPLES_UI "IMGUI" CACHE STRING "UI toolkit of the examples in examples/native: IMGUI, GLFW or NONE")
set_property(CACHE MVX_EXAMPLES_UI PROPERTY STRINGS IMGUI GLFW NONE)
if(NOT MVX_EXAMPLES_UI MATCHES "^(IMGUI|GLFW|NONE)$")
    message(FATAL_ERROR "MVX_EXAMPLES_UI must be IMGUI, GLFW or NONE (got '${MVX_EXAMPLES_UI}')")
endif()
if(MVX_BUILD_EXAMPLES AND NOT MVX_EXAMPLES_UI STREQUAL "NONE")
    set(MVX_BUILD_GLFW ON CACHE BOOL "" FORCE)
    if(MVX_EXAMPLES_UI STREQUAL "IMGUI")
        set(MVX_BUILD_IMGUI ON CACHE BOOL "" FORCE)
    endif()
endif()

if(MVX_BUILD_VOLUME AND NOT MVX_BUILD_IMAGING)
    message(FATAL_ERROR "MVX_BUILD_VOLUME requires MVX_BUILD_IMAGING")
endif()
if(MVX_BUILD_SEGMENTATION AND NOT MVX_BUILD_VOLUME)
    message(STATUS "MVX: MVX_BUILD_SEGMENTATION needs MVX_BUILD_VOLUME; not building MVX::Segmentation")
    set(MVX_BUILD_SEGMENTATION OFF)
endif()
if(MVX_BUILD_MEDICAL AND NOT MVX_BUILD_IMAGING)
    message(FATAL_ERROR "MVX_BUILD_MEDICAL requires MVX_BUILD_IMAGING")
endif()
foreach(_opt ENABLE_NATIVE_VULKAN_INTEROP)
    if(MVX_${_opt})
        message(FATAL_ERROR "MVX_${_opt} is not implemented yet (see docs/implementation_roadmap.md)")
    endif()
endforeach()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC OFF)

# One output directory so tests/examples find the MVX DLLs next to them.
if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
endif()

include(GNUInstallDirs)
include(MVXModule)
include(Dependencies)

add_subdirectory(src)

# The consumer-extension sources are shared by the example and the tests, so
# examples/ is configured when either is requested.
if(MVX_BUILD_EXAMPLES OR MVX_BUILD_TESTS)
    add_subdirectory(examples)
endif()
if(MVX_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(MVX_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()

if(MVX_INSTALL AND EXISTS "${CMAKE_CURRENT_LIST_DIR}/cmake/MVXInstall.cmake")
    include(MVXInstall)
endif()
