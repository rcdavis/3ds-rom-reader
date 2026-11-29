execute_process(COMMAND "${FIXTURE_GENERATOR}" --make-cli-fixtures "${TEST_DIR}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status STREQUAL "0")
    message(FATAL_ERROR "Fixture generation failed: ${error}")
endif()

execute_process(COMMAND "${VIEWER}" "${TEST_DIR}/cli-valid.3ds"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT output STREQUAL "/sub/xé😀\n" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Unexpected listing: status=${status}, output=${output}, error=${error}")
endif()

foreach(case IN ITEMS encrypted corrupt cycle)
    execute_process(COMMAND "${VIEWER}" "${TEST_DIR}/cli-${case}.3ds"
        RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
    if(status STREQUAL "0" OR error STREQUAL "")
        message(FATAL_ERROR "${case} image did not report an error")
    endif()
endforeach()

execute_process(COMMAND "${VIEWER}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(status STREQUAL "0" OR NOT error MATCHES "Usage:")
    message(FATAL_ERROR "Missing argument did not report usage")
endif()
execute_process(COMMAND "${VIEWER}" --help
    RESULT_VARIABLE status OUTPUT_VARIABLE output)
if(NOT status STREQUAL "0" OR NOT output MATCHES "Usage:")
    message(FATAL_ERROR "--help did not report usage")
endif()
execute_process(COMMAND "${VIEWER}" "${TEST_DIR}/does-not-exist.3ds"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(status STREQUAL "0" OR NOT error MATCHES "I/O error")
    message(FATAL_ERROR "Missing image did not report an I/O error")
endif()
file(REMOVE "${TEST_DIR}/cli-valid.3ds" "${TEST_DIR}/cli-encrypted.3ds"
    "${TEST_DIR}/cli-corrupt.3ds" "${TEST_DIR}/cli-cycle.3ds")
