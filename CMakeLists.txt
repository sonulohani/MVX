cmake_minimum_required(VERSION 3.25)

if(NOT DEFINED BUILD_SHARED_LIBS)
    set(BUILD_SHARED_LIBS ON CACHE BOOL "Build MVX as shared libraries")
endif()

project(MVX
    VERSION 0.1.0
    DESCRIPTION "GPU-accelerated medical visualization engine"
    LANGUAGES CXX)

list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/cmake")

# ---------------------------------------------------------------- options --
option(MVX_BUILD_TESTS       "Build the Qt Test suites"           ON)
option(MVX_BUILD_EXAMPLES    "Build the examples"                 ON)
option(MVX_BUILD_BENCHMARKS  "Build the benchmarks (none yet)"    OFF)
option(MVX_ENABLE_VULKAN     "Enable the Vulkan backend"          ON)
option(MVX_ENABLE_VALIDATION "Allow requesting Vulkan validation" ON)
option(MVX_FETCH_DEPENDENCIES
       "Download missing dependencies (EnTT) with FetchContent" OFF)
option(MVX_INSTALL           "Generate install/export rules"
       ${PROJECT_IS_TOP_LEVEL})

# MVX_BUILD_QTQUICK is optional. PICKING is reserved for a later phase: it is
# accepted so presets stay stable but builds nothing yet.
option(MVX_BUILD_QTQUICK     "Build MVX::QtQuick (QQuickRhiItem integration; needs Qt Quick)" OFF)
option(MVX_BUILD_IMAGING     "Build MVX::Imaging (image volumes, coordinate frames, CPU only)" ON)
option(MVX_BUILD_VOLUME      "Build MVX::Volume (GPU volume rendering; needs Imaging)"         ON)
option(MVX_BUILD_PICKING     "Build MVX::Picking (not implemented yet)" OFF)
option(MVX_BUILD_MEDICAL     "Build MVX::Medical (measurements; needs Imaging)"               ON)
option(MVX_ENABLE_NATIVE_VULKAN_INTEROP "Native Vulkan interop (not implemented yet)" OFF)
option(MVX_ENABLE_DICOM      "DICOM adapter (not implemented yet)"      OFF)
option(MVX_ENABLE_NIFTI      "NIfTI adapter (not implemented yet)"      OFF)

if(MVX_BUILD_VOLUME AND NOT MVX_BUILD_IMAGING)
    message(FATAL_ERROR "MVX_BUILD_VOLUME requires MVX_BUILD_IMAGING")
endif()
if(MVX_BUILD_MEDICAL AND NOT MVX_BUILD_IMAGING)
    message(FATAL_ERROR "MVX_BUILD_MEDICAL requires MVX_BUILD_IMAGING")
endif()
foreach(_opt PICKING)
    if(MVX_BUILD_${_opt})
        message(FATAL_ERROR "MVX_BUILD_${_opt} is not implemented yet (see docs/implementation_roadmap.md)")
    endif()
endforeach()
foreach(_opt ENABLE_NATIVE_VULKAN_INTEROP ENABLE_DICOM ENABLE_NIFTI)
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

if(MVX_INSTALL AND EXISTS "${CMAKE_CURRENT_LIST_DIR}/cmake/MVXInstall.cmake")
    include(MVXInstall)
endif()
