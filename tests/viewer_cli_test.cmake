set(work_dir "${TEST_DIR}/viewer-cli-test")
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

execute_process(COMMAND "${VIEWER}" "${work_dir}/cli-valid.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT output STREQUAL "/sub/xé😀\n" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Unexpected listing: status=${status}, output=${output}, error=${error}")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --videos "${work_dir}/cli-videos.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
set(expected_videos "/GOOD.MOFLEX\n/bad.moflex\n/sub/nested.moflex\n")
if(NOT status STREQUAL "0" OR NOT output STREQUAL expected_videos OR NOT error STREQUAL "")
    message(FATAL_ERROR "Unexpected video listing: status=${status}, output=${output}, error=${error}")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --video-info "${work_dir}/cli-videos.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
set(expected_video_info "/GOOD.MOFLEX streams=2\n  #0 video codec=Mobiclip(0) 400x240 fps=30/1\n  #1 audio codec=PCM16LE(2) 48000Hz channels=2\n/sub/nested.moflex streams=4\n  #0 video codec=unknown(7) 400x240 fps=30/1 stereo-layout=5\n  #1 audio codec=PCM16LE(2) 48000Hz channels=2\n  #2 data descriptor=4\n  #3 unknown descriptor=9\n")
if(status STREQUAL "0" OR NOT output STREQUAL expected_video_info
   OR NOT error STREQUAL "/bad.moflex: invalid or truncated 3DS image\n")
    message(FATAL_ERROR "Unexpected video info: status=${status}, output=${output}, error=${error}")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --video-info "${work_dir}/cli-valid.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT output STREQUAL "" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Unexpected output without videos: ${output}, ${error}")
endif()
foreach(option IN ITEMS --videos --video-info)
    execute_process(COMMAND "${VIEWER}" "${option}"
        WORKING_DIRECTORY "${work_dir}"
        RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
    if(status STREQUAL "0" OR NOT error MATCHES "Usage:")
        message(FATAL_ERROR "${option} without an image did not print usage")
    endif()
    check_log("${error}")
endforeach()

if(NOT VIDEO_ENABLED)
    execute_process(COMMAND "${VIEWER}" --export-video "${work_dir}/cli-export-video.3ds"
        /stereo.moflex "${work_dir}/video.mkv"
        WORKING_DIRECTORY "${work_dir}"
        RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
    if(status STREQUAL "0" OR NOT error MATCHES "ROM3DS_ENABLE_MOBICLIP=ON")
        message(FATAL_ERROR "Disabled video export was not reported: ${error}")
    endif()
    check_log("${error}")
endif()

execute_process(COMMAND "${VIEWER}" --waves "${work_dir}/cli-waves.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
set(wave "file=0 wave=0 PCM16 22050Hz channels=1 frames=3 loop=no")
if(NOT status STREQUAL "0" OR NOT error STREQUAL ""
   OR NOT output STREQUAL "/game.bcsar ${wave} name=SE_A,SE_B\n/pack.arc!s/a.snd ${wave}\n")
    message(FATAL_ERROR "Unexpected wave listing: status=${status}, output=${output}, error=${error}")
endif()
file(REMOVE "${work_dir}/wave.wav")
execute_process(COMMAND "${VIEWER}" --export-wave "${work_dir}/cli-waves.3ds"
    "/pack.arc!s/a.snd" 0 0 "${work_dir}/wave.wav"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(NOT status STREQUAL "0" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Wave export failed: ${status}, ${error}")
endif()
file(READ "${work_dir}/wave.wav" wav HEX)
# RIFF header for mono 22050 Hz 16-bit PCM, followed by the three samples.
string(CONCAT expected_wav
    "524946462a00000057415645666d7420" "10000000010001002256000044ac0000"
    "020010006461746106000000" "6400feffff7f")
if(NOT wav STREQUAL expected_wav)
    message(FATAL_ERROR "Unexpected WAV contents: ${wav}")
endif()
file(REMOVE "${work_dir}/wave.wav")
execute_process(COMMAND "${VIEWER}" --export-wave "${work_dir}/cli-waves.3ds"
    /game.bcsar 0 1 "${work_dir}/wave.wav"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "no wave 1 in file 0"
   OR EXISTS "${work_dir}/wave.wav")
    message(FATAL_ERROR "Missing wave was not reported: ${error}")
endif()
check_log("${error}")
execute_process(COMMAND "${VIEWER}" --export-wave "${work_dir}/cli-waves.3ds"
    /game.bcsar 0 -1 "${work_dir}/wave.wav"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "Usage:")
    message(FATAL_ERROR "Negative wave index was accepted: ${error}")
endif()

execute_process(COMMAND "${VIEWER}" --sound-effects "${work_dir}/cli-waves.3ds" /game.bcsar
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT error STREQUAL ""
   OR NOT output STREQUAL "/game.bcsar sound=0 name=SE_B\n/game.bcsar sound=1 name=SE_A\n")
    message(FATAL_ERROR "Unexpected effect listing: ${status}, ${output}, ${error}")
endif()

file(REMOVE "${work_dir}/effect.wav")
execute_process(COMMAND "${VIEWER}" --export-effect "${work_dir}/cli-waves.3ds"
    /game.bcsar 0 "${work_dir}/effect.wav"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(NOT status STREQUAL "0" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Effect export failed: ${status}, ${error}")
endif()
file(READ "${work_dir}/effect.wav" effect_wav HEX)
set(expected_effect "524946463000000057415645666d74201000000001000200225600008858010004001000646174610c00000047004700ffffffff825a825a")
if(NOT effect_wav STREQUAL expected_effect)
    message(FATAL_ERROR "Unexpected effect WAV: ${effect_wav}")
endif()

file(REMOVE "${work_dir}/effect.wav")
execute_process(COMMAND "${VIEWER}" --export-effect "${work_dir}/cli-loop-effect.3ds"
    /game.bcsar 0 "${work_dir}/effect.wav"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "looping effects require duration-ms"
   OR EXISTS "${work_dir}/effect.wav")
    message(FATAL_ERROR "Loop without duration was not rejected: ${error}")
endif()
check_log("${error}")
execute_process(COMMAND "${VIEWER}" --export-effect "${work_dir}/cli-loop-effect.3ds"
    /game.bcsar 0 "${work_dir}/effect.wav" 10
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(NOT status STREQUAL "0" OR NOT error STREQUAL "" OR NOT EXISTS "${work_dir}/effect.wav")
    message(FATAL_ERROR "Loop effect export failed: ${status}, ${error}")
endif()
file(SIZE "${work_dir}/effect.wav" effect_size)
if(effect_size LESS 928 OR effect_size GREATER 1376)
    message(FATAL_ERROR "Loop effect has an unexpected duration: ${effect_size}")
endif()

execute_process(COMMAND "${VIEWER}" --export-effect "${work_dir}/cli-waves.3ds"
    /game.bcsar 0 "${work_dir}/effect.wav" 0
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "Usage:")
    message(FATAL_ERROR "Zero explicit duration was accepted: ${error}")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --export-effect "${work_dir}/cli-waves.3ds"
    /game.bcsar 0 "${work_dir}/cli-waves.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "Cannot overwrite")
    message(FATAL_ERROR "Effect export did not protect the ROM: ${error}")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --export-effect "${work_dir}/cli-waves.3ds"
    /game.bcsar 100 "${work_dir}/effect.wav"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "no sound 100")
    message(FATAL_ERROR "Missing effect was not reported: ${error}")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --textures "${work_dir}/cli-textures.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT output STREQUAL "/ROOT.BCTEX\n/sub/nested.bctex\n"
   OR NOT error STREQUAL "")
    message(FATAL_ERROR "Unexpected texture listing: status=${status}, output=${output}, error=${error}")
endif()
check_log("${error}")
execute_process(COMMAND "${VIEWER}" --texture-info "${work_dir}/cli-texture-info.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(status STREQUAL "0" OR NOT output STREQUAL "/good.bctex 8x8 ETC1A4 mips=1 name=Tex\n"
   OR NOT error STREQUAL "/bad.bctex: invalid or truncated 3DS image\n")
    message(FATAL_ERROR "Unexpected texture info: status=${status}, output=${output}, error=${error}")
endif()
check_log("${error}")
execute_process(COMMAND "${VIEWER}" --texture-info "${work_dir}/cli-textures.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(status STREQUAL "0" OR NOT output STREQUAL "" OR NOT error MATCHES "ROOT.BCTEX")
    message(FATAL_ERROR "Invalid textures were not all reported: ${output}, ${error}")
endif()
execute_process(COMMAND "${VIEWER}" --models "${work_dir}/cli-models.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
set(expected_models "/model.bcres name=Mdl\n/pack.arc!d/n.arc/x/m.bcres name=Mdl\n/pack.zrc!d/n.arc/x/m.bcres name=Mdl\n")
if(status STREQUAL "0" OR NOT output STREQUAL expected_models
   OR NOT error STREQUAL "/bad.arc: invalid or truncated 3DS image\n")
    message(FATAL_ERROR "Unexpected model listing: status=${status}, output=${output}, error=${error}")
endif()
check_log("${error}")
execute_process(COMMAND "${VIEWER}" --bcres-info "${work_dir}/cli-models.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
set(expected_info "/model.bcres models=1\n/pack.arc!d/n.arc/x/m.bcres models=1\n/pack.zrc!d/n.arc/x/m.bcres models=1\n")
if(status STREQUAL "0" OR NOT output STREQUAL expected_info
   OR NOT error STREQUAL "/bad.arc: invalid or truncated 3DS image\n")
    message(FATAL_ERROR "Unexpected bcres info: status=${status}, output=${output}, error=${error}")
endif()
check_log("${error}")
execute_process(COMMAND "${VIEWER}" --bcres-info "${work_dir}/cli-models.3ds" "/pack.zrc!d/n.arc/x/m.bcres"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT error STREQUAL ""
   OR NOT output STREQUAL "/pack.zrc!d/n.arc/x/m.bcres\n  models Mdl\n")
    message(FATAL_ERROR "Unexpected single bcres: status=${status}, output=${output}, error=${error}")
endif()
execute_process(COMMAND "${VIEWER}" --bcres-info "${work_dir}/cli-models.3ds" "/pack.arc"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT error STREQUAL ""
   OR NOT output STREQUAL "/pack.arc!d/n.arc/x/m.bcres\n  models Mdl\n")
    message(FATAL_ERROR "Unexpected bcres in archive: status=${status}, output=${output}, error=${error}")
endif()
execute_process(COMMAND "${VIEWER}" --bcres-info "${work_dir}/cli-models.3ds" "/missing.bcres"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(status STREQUAL "0" OR NOT output STREQUAL "" OR NOT error MATCHES "no bcres found")
    message(FATAL_ERROR "Missing bcres was not reported: ${output}, ${error}")
endif()
execute_process(COMMAND "${VIEWER}" --bcres-info
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "Usage")
    message(FATAL_ERROR "bcres info without an image did not print usage")
endif()
execute_process(COMMAND "${VIEWER}" --models "${work_dir}/cli-valid.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT output STREQUAL "" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Unexpected output without models: ${output}, ${error}")
endif()
execute_process(COMMAND "${VIEWER}" --models "${work_dir}/cli-corrupt.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR error STREQUAL "")
    message(FATAL_ERROR "Models did not report corrupt input")
endif()
execute_process(COMMAND "${VIEWER}" --models
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR NOT error MATCHES "Usage")
    message(FATAL_ERROR "Models without an image did not print usage")
endif()
execute_process(COMMAND "${VIEWER}" --texture-info "${work_dir}/cli-valid.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT output STREQUAL "" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Unexpected output without textures: ${output}, ${error}")
endif()
execute_process(COMMAND "${VIEWER}" --texture-info "${work_dir}/cli-corrupt.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR error STREQUAL "")
    message(FATAL_ERROR "Texture info did not report corrupt input")
endif()
check_log("${error}")
execute_process(COMMAND "${VIEWER}" --texture-info
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(status STREQUAL "0" OR NOT error MATCHES "--texture-info")
    message(FATAL_ERROR "Missing texture-info argument did not report usage")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}" --textures "${work_dir}/cli-valid.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT output STREQUAL "" OR NOT error STREQUAL "")
    message(FATAL_ERROR "Unexpected non-texture listing: status=${status}, output=${output}, error=${error}")
endif()
execute_process(COMMAND "${VIEWER}" "${work_dir}/cli-textures.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT output MATCHES "/fake.bctex.bak" OR
   NOT output MATCHES "/sub/readme.txt")
    message(FATAL_ERROR "Default listing no longer includes non-textures: ${output}, ${error}")
endif()

foreach(case IN ITEMS encrypted corrupt cycle)
    execute_process(COMMAND "${VIEWER}" "${work_dir}/cli-${case}.3ds"
        WORKING_DIRECTORY "${work_dir}"
        RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
    if(status STREQUAL "0" OR error STREQUAL "")
        message(FATAL_ERROR "${case} image did not report an error")
    endif()
    check_log("${error}")
endforeach()
execute_process(COMMAND "${VIEWER}" --textures "${work_dir}/cli-corrupt.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error OUTPUT_QUIET)
if(status STREQUAL "0" OR error STREQUAL "")
    message(FATAL_ERROR "Texture listing did not report corrupt input")
endif()
check_log("${error}")

execute_process(COMMAND "${VIEWER}"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(status STREQUAL "0" OR NOT error MATCHES "Usage:")
    message(FATAL_ERROR "Missing argument did not report usage")
endif()
check_log("${error}")
execute_process(COMMAND "${VIEWER}" --textures
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(status STREQUAL "0" OR NOT error MATCHES "Usage:")
    message(FATAL_ERROR "Missing texture argument did not report usage")
endif()
check_log("${error}")
execute_process(COMMAND "${VIEWER}" --help
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT output MATCHES "Usage:")
    message(FATAL_ERROR "--help did not report usage")
endif()
check_log("${error}")
execute_process(COMMAND "${VIEWER}" "${work_dir}/does-not-exist.3ds"
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(status STREQUAL "0" OR NOT error MATCHES "I/O error")
    message(FATAL_ERROR "Missing image did not report an I/O error")
endif()
check_log("${error}")

set(same_dir "${work_dir}/same-file")
file(MAKE_DIRECTORY "${same_dir}")
configure_file("${work_dir}/cli-valid.3ds" "${same_dir}/3dsrom-viewer-error.log" COPYONLY)
file(SHA256 "${same_dir}/3dsrom-viewer-error.log" original_hash)
execute_process(COMMAND "${VIEWER}" "${same_dir}/3dsrom-viewer-error.log"
    WORKING_DIRECTORY "${same_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
file(SHA256 "${same_dir}/3dsrom-viewer-error.log" current_hash)
if(status STREQUAL "0" OR NOT error MATCHES "it is the input image"
   OR NOT original_hash STREQUAL current_hash)
    message(FATAL_ERROR "Input image was not protected from log overwrite: ${error}")
endif()
execute_process(COMMAND "${VIEWER}" --textures "${same_dir}/3dsrom-viewer-error.log"
    WORKING_DIRECTORY "${same_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
file(SHA256 "${same_dir}/3dsrom-viewer-error.log" current_hash)
if(status STREQUAL "0" OR NOT error MATCHES "it is the input image"
   OR NOT original_hash STREQUAL current_hash)
    message(FATAL_ERROR "Texture listing did not protect the input image: ${error}")
endif()
file(REMOVE "${same_dir}/3dsrom-viewer-error.log")

set(blocked_dir "${work_dir}/blocked")
file(MAKE_DIRECTORY "${blocked_dir}/3dsrom-viewer-error.log")
execute_process(COMMAND "${VIEWER}" --help
    WORKING_DIRECTORY "${blocked_dir}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(status STREQUAL "0" OR NOT error MATCHES "Cannot open 3dsrom-viewer-error.log")
    message(FATAL_ERROR "Log open failure was not reported: ${error}")
endif()

if(UNIX AND EXISTS "/dev/full")
    set(full_dir "${work_dir}/full")
    file(MAKE_DIRECTORY "${full_dir}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E create_symlink /dev/full
        "${full_dir}/3dsrom-viewer-error.log" RESULT_VARIABLE status)
    if(NOT status STREQUAL "0")
        message(FATAL_ERROR "Could not create /dev/full test link")
    endif()
    execute_process(COMMAND "${VIEWER}" "${work_dir}/does-not-exist.3ds"
        WORKING_DIRECTORY "${full_dir}" RESULT_VARIABLE status ERROR_VARIABLE error)
    if(status STREQUAL "0" OR NOT error MATCHES "Cannot write to 3dsrom-viewer-error.log")
        message(FATAL_ERROR "Log write failure was not reported: ${error}")
    endif()
    file(REMOVE "${full_dir}/3dsrom-viewer-error.log")
endif()
file(REMOVE "${work_dir}/cli-valid.3ds" "${work_dir}/cli-encrypted.3ds"
    "${work_dir}/cli-corrupt.3ds" "${work_dir}/cli-cycle.3ds"
    "${work_dir}/cli-textures.3ds" "${work_dir}/cli-texture-info.3ds"
    "${work_dir}/cli-models.3ds" "${work_dir}/cli-videos.3ds" "${work_dir}/cli-export-video.3ds"
    "${work_dir}/cli-waves.3ds"
    "${work_dir}/3dsrom-viewer-error.log")
