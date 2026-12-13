# Dependency discovery. See docs/dependencies.md.
#
#   Required:  Vulkan (loader + headers + glslc), EnTT
#   Optional:  Qt 6 (only MVX::QtQuick and the Qt Test suites), GLFW (MVX::Glfw), Dear ImGui (MVX::ImGui)

set(MVX_QT_MIN_VERSION 6.8)
set(MVX_ENTT_VERSION   4.0.0)

find_package(Vulkan REQUIRED)
include(MVXShaders)

# ---- Qt: only when something asks for it -----------------------------------
set(MVX_HAVE_QT OFF)
if(MVX_BUILD_QTQUICK)
    find_package(Qt6 ${MVX_QT_MIN_VERSION} REQUIRED COMPONENTS Core Gui GuiPrivate Qml Quick)
    set(MVX_HAVE_QT ON)
endif()
if(MVX_BUILD_TESTS)
    find_package(Qt6 ${MVX_QT_MIN_VERSION} QUIET COMPONENTS Core Test)
    if(Qt6_FOUND)
        set(MVX_HAVE_QT ON)
    else()
        message(WARNING "MVX: Qt Test was not found, so the test suites are disabled "
                        "(MVX itself does not need Qt). Install Qt 6 or pass -DMVX_BUILD_TESTS=OFF.")
        set(MVX_BUILD_TESTS OFF)
    endif()
endif()

find_package(EnTT ${MVX_ENTT_VERSION} CONFIG QUIET)
if(NOT TARGET EnTT::EnTT)
    if(MVX_FETCH_DEPENDENCIES)
        include(FetchContent)
        FetchContent_Declare(EnTT
            GIT_REPOSITORY https://github.com/skypjack/entt.git
            GIT_TAG        v${MVX_ENTT_VERSION}
            GIT_SHALLOW    TRUE
            SYSTEM
            EXCLUDE_FROM_ALL)
        set(ENTT_INSTALL OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(EnTT)
        set(MVX_ENTT_FETCHED ON)
    else()
        message(FATAL_ERROR
            "EnTT >= ${MVX_ENTT_VERSION} was not found. Install it, point "
            "CMAKE_PREFIX_PATH at it, or configure with -DMVX_FETCH_DEPENDENCIES=ON.")
    endif()
endif()

# ---- windowing / UI integrations ---------------------------------------------
if(MVX_BUILD_GLFW)
    find_package(glfw3 3.3 CONFIG QUIET)
    if(NOT TARGET glfw)
        if(MVX_FETCH_DEPENDENCIES)
            include(FetchContent)
            FetchContent_Declare(glfw
                GIT_REPOSITORY https://github.com/glfw/glfw.git
                GIT_TAG        3.4
                GIT_SHALLOW    TRUE
                SYSTEM
                EXCLUDE_FROM_ALL)
            set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
            set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
            set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
            set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
            FetchContent_MakeAvailable(glfw)
        else()
            message(FATAL_ERROR "MVX_BUILD_GLFW needs GLFW >= 3.3. Install it, or configure with -DMVX_FETCH_DEPENDENCIES=ON.")
        endif()
    endif()
endif()

if(MVX_BUILD_IMGUI)
    # Dear ImGui is built from source (core + Vulkan backend, plus the GLFW backend when MVX_BUILD_GLFW).
    # Point MVX_IMGUI_DIR at an existing checkout, or enable MVX_FETCH_DEPENDENCIES.
    if(NOT MVX_IMGUI_DIR)
        if(MVX_FETCH_DEPENDENCIES)
            include(FetchContent)
            FetchContent_Declare(imgui
                GIT_REPOSITORY https://github.com/ocornut/imgui.git
                GIT_TAG        v1.92.9
                GIT_SHALLOW    TRUE)
            FetchContent_GetProperties(imgui)
            if(NOT imgui_POPULATED)
                FetchContent_Populate(imgui)
            endif()
            set(MVX_IMGUI_DIR "${imgui_SOURCE_DIR}")
        else()
            message(FATAL_ERROR "MVX_BUILD_IMGUI needs Dear ImGui. Set -DMVX_IMGUI_DIR=<checkout> or -DMVX_FETCH_DEPENDENCIES=ON.")
        endif()
    endif()
    set(_imgui_src ${MVX_IMGUI_DIR}/imgui.cpp ${MVX_IMGUI_DIR}/imgui_draw.cpp ${MVX_IMGUI_DIR}/imgui_tables.cpp
                   ${MVX_IMGUI_DIR}/imgui_widgets.cpp ${MVX_IMGUI_DIR}/backends/imgui_impl_vulkan.cpp)
    if(MVX_BUILD_GLFW)
        list(APPEND _imgui_src ${MVX_IMGUI_DIR}/backends/imgui_impl_glfw.cpp)
    endif()
    # One copy of ImGui's global state per process: a STATIC archive would be linked into both libmvx_imgui and
    # the application when MVX is built as shared libraries (two GImGui / backend instances), so it follows
    # BUILD_SHARED_LIBS and exports all of its symbols.
    if(BUILD_SHARED_LIBS)
        add_library(mvx_imgui_lib SHARED ${_imgui_src})
        set_target_properties(mvx_imgui_lib PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON
            CXX_VISIBILITY_PRESET default VISIBILITY_INLINES_HIDDEN OFF)
    else()
        add_library(mvx_imgui_lib STATIC ${_imgui_src})
    endif()
    set_target_properties(mvx_imgui_lib PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_include_directories(mvx_imgui_lib SYSTEM PUBLIC ${MVX_IMGUI_DIR} ${MVX_IMGUI_DIR}/backends)
    target_link_libraries(mvx_imgui_lib PUBLIC Vulkan::Vulkan)
    if(MVX_BUILD_GLFW)
        target_link_libraries(mvx_imgui_lib PUBLIC glfw)
    endif()
    add_library(imgui::imgui ALIAS mvx_imgui_lib)
endif()
