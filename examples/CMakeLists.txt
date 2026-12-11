add_subdirectory(custom_extension)   # library always; the program only with MVX_BUILD_EXAMPLES
if(MVX_BUILD_EXAMPLES)
    add_subdirectory(triangle)
    if(MVX_BUILD_QTQUICK)
        add_subdirectory(qtquick_viewer)
    endif()
endif()
