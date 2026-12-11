# Install and export rules. Included from the top-level CMakeLists when MVX_INSTALL=ON.

include(CMakePackageConfigHelpers)

# Scene links EnTT (header-only) publicly, so an installed package needs an EnTT
# the consumer can find_package(). A copy pulled in by FetchContent is not part
# of any export set.
get_target_property(_entt_imported EnTT::EnTT IMPORTED)
if(NOT _entt_imported)
    message(FATAL_ERROR "MVX_INSTALL=ON needs an installed EnTT (find_package). The "
        "FetchContent copy cannot be exported; install EnTT first or set MVX_INSTALL=OFF.")
endif()

set(MVX_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/MVX")

foreach(module IN LISTS MVX_ALL_MODULES)
    string(TOLOWER "${module}" lower)
    install(TARGETS mvx_${lower}
        EXPORT MVXTargets
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
endforeach()

# Public headers plus the generated ones (Export.hpp per module, core/Version.hpp).
install(DIRECTORY "${PROJECT_SOURCE_DIR}/include/mvx" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        FILES_MATCHING PATTERN "*.hpp")
install(DIRECTORY "${CMAKE_BINARY_DIR}/generated/mvx" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        FILES_MATCHING PATTERN "*.hpp")

install(EXPORT MVXTargets NAMESPACE MVX:: DESTINATION ${MVX_INSTALL_CMAKEDIR})

string(REPLACE ";" " " MVX_MODULE_LIST_STR "${MVX_ALL_MODULES}")
configure_package_config_file(
    "${PROJECT_SOURCE_DIR}/cmake/MVXConfig.cmake.in"
    "${CMAKE_BINARY_DIR}/MVXConfig.cmake"
    INSTALL_DESTINATION ${MVX_INSTALL_CMAKEDIR})
write_basic_package_version_file(
    "${CMAKE_BINARY_DIR}/MVXConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion)
install(FILES "${CMAKE_BINARY_DIR}/MVXConfig.cmake" "${CMAKE_BINARY_DIR}/MVXConfigVersion.cmake"
        DESTINATION ${MVX_INSTALL_CMAKEDIR})
