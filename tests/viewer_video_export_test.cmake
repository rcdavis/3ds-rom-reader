set(work_dir "${TEST_DIR}/viewer-video-export-test")
file(MAKE_DIRECTORY "${work_dir}")

function(check_log error)
    file(READ "${work_dir}/3dsrom-viewer-error.log" log)
    if(NOT log STREQUAL error)
        message(FATAL_ERROR "Log differs from stderr: log=${log}, stderr=${error}")
    endif()
endfunction()

execute_process(COMMAND "${FIXTURE_GENERATOR}" --make-cli-fixtures "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status STREQUAL "0")
    message(FATAL_ERROR "Fixture generation failed: ${error}")
endif()

foreach(eye IN ITEMS stereo right mono audio pcm fast)
    if(eye STREQUAL "stereo")
        set(stream_arg)
    else()
        set(stream_arg 0)
    endif()
    execute_process(COMMAND "${VIEWER}" --export-video "${work_dir}/cli-export-video.3ds"
        "/${eye}.moflex" "${work_dir}/${eye}.mkv" ${stream_arg}
        WORKING_DIRECTORY "${work_dir}"
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT status STREQUAL "0" OR NOT error STREQUAL ""
       OR NOT output STREQUAL "/${eye}.moflex -> ${work_dir}/${eye}.mkv\n")
        message(FATAL_ERROR "Export failed: ${status}, ${output}, ${error}")
    endif()
    check_log("${error}")
    if(eye STREQUAL "stereo")
        set(layout left-first)
    elseif(eye STREQUAL "right")
        set(layout right-first)
    elseif(eye STREQUAL "audio" OR eye STREQUAL "pcm" OR eye STREQUAL "fast")
        set(layout "${eye}")
    else()
        set(layout mono)
    endif()
    execute_process(COMMAND "${VERIFY}" "${work_dir}/${eye}.mkv" "${layout}"
        RESULT_VARIABLE status ERROR_VARIABLE error)
    if(NOT status STREQUAL "0")
        message(FATAL_ERROR "Exported video verification failed: ${status}, ${error}")
    endif()
endforeach()

execute_process(COMMAND "${VIEWER}" --export-video "${work_dir}/cli-export-video.3ds"
    /bad-audio.moflex "${work_dir}/bad-audio.mkv"
    WORKING_DIRECTORY "${work_dir}" RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "opening audio decoder"
   OR EXISTS "${work_dir}/bad-audio.mkv")
    message(FATAL_ERROR "Unsupported audio was not rejected: ${error}")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --export-video "${work_dir}/cli-export-video.3ds"
    /broken.moflex "${work_dir}/broken.mkv"
    WORKING_DIRECTORY "${work_dir}" RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "decoding or writing audio")
    message(FATAL_ERROR "Malformed audio was not rejected: ${error}")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --export-video "${work_dir}/cli-export-video.3ds"
    /odd.moflex "${work_dir}/odd.mkv"
    WORKING_DIRECTORY "${work_dir}" RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "incomplete stereoscopic pair")
    message(FATAL_ERROR "Incomplete stereoscopic pair was not rejected: ${error}")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --export-video "${work_dir}/cli-export-video.3ds"
    /missing.moflex "${work_dir}/missing.mkv"
    WORKING_DIRECTORY "${work_dir}" RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "no video found" OR EXISTS "${work_dir}/missing.mkv")
    message(FATAL_ERROR "Missing video was not reported: ${error}")
endif()
check_log("${error}")

foreach(stream IN ITEMS 1 256 invalid)
    execute_process(COMMAND "${VIEWER}" --export-video "${work_dir}/cli-export-video.3ds"
        /stereo.moflex "${work_dir}/bad-stream.mkv" "${stream}"
        WORKING_DIRECTORY "${work_dir}" RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
    if(status STREQUAL "0" OR error STREQUAL "" OR EXISTS "${work_dir}/bad-stream.mkv")
        message(FATAL_ERROR "Invalid stream ${stream} was not rejected: ${error}")
    endif()
    check_log("${error}")
endforeach()

file(WRITE "${work_dir}/unchanged.mkv" "unchanged")
execute_process(COMMAND "${VIEWER}" --export-video "${work_dir}/cli-videos.3ds"
    /bad.moflex "${work_dir}/unchanged.mkv"
    WORKING_DIRECTORY "${work_dir}" RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
file(READ "${work_dir}/unchanged.mkv" sentinel)
if(status STREQUAL "0" OR error STREQUAL "" OR NOT sentinel STREQUAL "unchanged")
    message(FATAL_ERROR "Malformed video was not rejected safely: ${error}")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --export-video "${work_dir}/cli-videos.3ds"
    /sub/nested.moflex "${work_dir}/unsupported.mkv"
    WORKING_DIRECTORY "${work_dir}" RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "unsupported stereoscopic layout"
   OR EXISTS "${work_dir}/unsupported.mkv")
    message(FATAL_ERROR "Unsupported layout was not rejected: ${error}")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --export-video "${work_dir}/cli-export-video.3ds"
    /stereo.moflex "${work_dir}/missing-directory/output.mkv"
    WORKING_DIRECTORY "${work_dir}" RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "opening MKV output")
    message(FATAL_ERROR "Output I/O failure was not reported: ${error}")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --export-video
    WORKING_DIRECTORY "${work_dir}" RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "Usage:")
    message(FATAL_ERROR "Missing export arguments were not reported: ${error}")
endif()
check_log("${error}")

file(SHA256 "${work_dir}/cli-export-video.3ds" before)
execute_process(COMMAND "${VIEWER}" --export-video "${work_dir}/cli-export-video.3ds"
    /stereo.moflex "${work_dir}/cli-export-video.3ds"
    WORKING_DIRECTORY "${work_dir}" RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
file(SHA256 "${work_dir}/cli-export-video.3ds" after)
if(status STREQUAL "0" OR NOT error MATCHES "input image" OR NOT before STREQUAL after)
    message(FATAL_ERROR "Input overwrite was not prevented: ${error}")
endif()
check_log("${error}")

file(REMOVE "${work_dir}/cli-valid.3ds" "${work_dir}/cli-encrypted.3ds"
    "${work_dir}/cli-corrupt.3ds" "${work_dir}/cli-cycle.3ds"
    "${work_dir}/cli-textures.3ds" "${work_dir}/cli-texture-info.3ds"
    "${work_dir}/cli-models.3ds" "${work_dir}/cli-videos.3ds"
    "${work_dir}/cli-export-video.3ds" "${work_dir}/stereo.mkv"
    "${work_dir}/right.mkv" "${work_dir}/mono.mkv" "${work_dir}/audio.mkv"
    "${work_dir}/pcm.mkv" "${work_dir}/fast.mkv" "${work_dir}/odd.mkv" "${work_dir}/broken.mkv"
    "${work_dir}/unchanged.mkv"
    "${work_dir}/3dsrom-viewer-error.log")
