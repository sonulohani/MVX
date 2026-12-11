# Dependency discovery. See docs/dependencies.md.

set(MVX_QT_MIN_VERSION 6.12)
set(MVX_ENTT_VERSION   3.16.0)

set(_qt_components Core Gui GuiPrivate ShaderTools)
if(MVX_BUILD_TESTS)
    list(APPEND _qt_components Test)
endif()
if(MVX_BUILD_QTQUICK)
    list(APPEND _qt_components Qml Quick)
endif()
find_package(Qt6 ${MVX_QT_MIN_VERSION} REQUIRED COMPONENTS ${_qt_components})

if(MVX_ENABLE_VULKAN)
    find_package(Vulkan REQUIRED)   # Vulkan::Headers is needed by QRhiVulkanInitParams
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
