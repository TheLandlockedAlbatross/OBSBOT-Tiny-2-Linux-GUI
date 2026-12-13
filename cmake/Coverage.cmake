# Coverage support: gcc --coverage instrumentation plus a `coverage` target that
# runs the tests and summarises line coverage with gcov (no extra tools needed).
# If gcovr is available on PATH it is used too, for an HTML report.

if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    message(WARNING "OBSBOT_COVERAGE expects GCC; coverage numbers may be missing with ${CMAKE_CXX_COMPILER_ID}")
endif()

function(obsbot_enable_coverage target)
    target_compile_options(${target} PRIVATE --coverage -O0 -g)
    target_link_options(${target} PUBLIC --coverage)
endfunction()

find_package(Python3 COMPONENTS Interpreter)
find_program(GCOV_EXECUTABLE gcov)
find_program(GCOVR_EXECUTABLE gcovr)

if(Python3_FOUND AND GCOV_EXECUTABLE)
    add_custom_target(coverage
        COMMAND ${CMAKE_COMMAND} -E env QT_QPA_PLATFORM=offscreen
                ${CMAKE_CTEST_COMMAND} --output-on-failure
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/scripts/coverage.py
                --build ${CMAKE_BINARY_DIR} --source ${PROJECT_SOURCE_DIR}
                --gcov ${GCOV_EXECUTABLE}
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        COMMENT "Running tests and summarising coverage"
        USES_TERMINAL)
else()
    message(WARNING "coverage target disabled: python3 or gcov not found")
endif()

if(GCOVR_EXECUTABLE)
    add_custom_target(coverage-html
        COMMAND ${GCOVR_EXECUTABLE} -r ${PROJECT_SOURCE_DIR} --filter ${PROJECT_SOURCE_DIR}/src
                --html-details ${CMAKE_BINARY_DIR}/coverage/index.html ${CMAKE_BINARY_DIR}
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        COMMENT "gcovr HTML report in ${CMAKE_BINARY_DIR}/coverage/")
else()
    message(STATUS "gcovr not found: only the text coverage summary is available")
endif()
