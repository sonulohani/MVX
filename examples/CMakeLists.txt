add_subdirectory(custom_extension)   # library always; the program only with MVX_BUILD_EXAMPLES
if(MVX_BUILD_EXAMPLES)
    # Headless / Qt-free
    add_subdirectory(triangle)
    if(MVX_BUILD_VOLUME AND MVX_BUILD_MEDICAL)
        add_subdirectory(volume_viewer)
    endif()
    # Demo data shared by the annotation examples
    if(TARGET MVX::Annotation)
        add_subdirectory(common)
    endif()
    # GLFW (+ Dear ImGui) windowed examples; the toolkit is chosen with MVX_EXAMPLES_UI
    if(NOT MVX_EXAMPLES_UI STREQUAL "NONE")
        add_subdirectory(native)
    endif()
    # Qt Quick examples
    if(MVX_BUILD_QTQUICK)
        add_subdirectory(qtquick)
    endif()
endif()
