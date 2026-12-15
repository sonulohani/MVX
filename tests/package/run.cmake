# Installs the build tree into a scratch prefix, then configures, builds and runs tests/package/consumer against
# that prefix alone. Arguments (-D): BUILD_DIR SOURCE_DIR WORK_DIR MVX_VERSION CONFIG GENERATOR CXX MAKE_PROGRAM PREFIX_PATH
file(REMOVE_RECURSE "${WORK_DIR}")
set(prefix "${WORK_DIR}/prefix")
string(REPLACE "|" ";" PREFIX_PATH "${PREFIX_PATH}")

function(run what)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "${what} failed (${rc})\n${out}\n${err}")
    endif()
    set(last_output "${out}" PARENT_SCOPE)
endfunction()

run("install" ${CMAKE_COMMAND} --install "${BUILD_DIR}" --prefix "${prefix}" --config ${CONFIG})

# The prefix path is a list; an initial-cache file carries it without any quoting trouble.
file(WRITE "${WORK_DIR}/initial.cmake" "set(CMAKE_PREFIX_PATH \"${prefix};${PREFIX_PATH}\" CACHE STRING \"\")\n")
set(args -S "${SOURCE_DIR}" -B "${WORK_DIR}/build" -C "${WORK_DIR}/initial.cmake" -DCMAKE_BUILD_TYPE=${CONFIG}
         -DMVX_VERSION=${MVX_VERSION})
if(GENERATOR)
    list(APPEND args -G "${GENERATOR}")
endif()
if(CXX)
    list(APPEND args "-DCMAKE_CXX_COMPILER=${CXX}")
endif()
if(MAKE_PROGRAM)
    list(APPEND args "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}")
endif()
run("configure the consumer" ${CMAKE_COMMAND} ${args})
run("build the consumer" ${CMAKE_COMMAND} --build "${WORK_DIR}/build" --config ${CONFIG})

set(consumer "${WORK_DIR}/build/consumer")
if(EXISTS "${consumer}.exe")
    set(consumer "${consumer}.exe")
endif()
# shared libraries: the installed bin/ (Windows) must be findable
if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "${prefix}/bin;$ENV{PATH}")
else()
    set(ENV{LD_LIBRARY_PATH} "${prefix}/lib:$ENV{LD_LIBRARY_PATH}")
endif()
run("run the consumer" "${consumer}")
message(STATUS "${last_output}")
