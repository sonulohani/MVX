# Installs the build and builds an application against the installed package alone (needs the install rules, which
# exist only when EnTT comes from find_package: see cmake/MVXInstall.cmake).
get_target_property(_entt_imported EnTT::EnTT IMPORTED)
if(NOT MVX_INSTALL OR NOT _entt_imported)
    message(STATUS "MVX: package consumer test skipped (needs MVX_INSTALL=ON and an installed EnTT)")
    return()
endif()

string(REPLACE ";" "|" _prefix_path "${CMAKE_PREFIX_PATH}")   # a list cannot travel through -D
add_test(NAME package_install_consume
    COMMAND ${CMAKE_COMMAND}
        -DBUILD_DIR=${CMAKE_BINARY_DIR}
        -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/consumer
        -DMVX_VERSION=${PROJECT_VERSION}
        -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/work
        -DCONFIG=$<IF:$<CONFIG:>,Release,$<CONFIG>>
        -DGENERATOR=${CMAKE_GENERATOR}
        -DCXX=${CMAKE_CXX_COMPILER}
        -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}
        "-DPREFIX_PATH=${_prefix_path}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/run.cmake)
set_tests_properties(package_install_consume PROPERTIES LABELS cpu TIMEOUT 900)
