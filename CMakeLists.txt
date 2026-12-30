cmake_minimum_required(VERSION 3.14)
project(3ds_rom_reader VERSION 0.1.0 LANGUAGES C)

add_subdirectory(lib)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    add_subdirectory(viewer-cli)
    include(CTest)
    if(BUILD_TESTING)
        add_executable(3dsrom_test tests/3dsrom_test.c)
        target_link_libraries(3dsrom_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dsrom_test COMMAND 3dsrom_test)
        add_executable(3dsbctex_test tests/3dsbctex_test.c)
        target_link_libraries(3dsbctex_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dsbctex_test COMMAND 3dsbctex_test)
        add_executable(3dsbcstm_test tests/3dsbcstm_test.c)
        target_link_libraries(3dsbcstm_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dsbcstm_test COMMAND 3dsbcstm_test)
        add_executable(3dsmoflex_test tests/3dsmoflex_test.c)
        target_link_libraries(3dsmoflex_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dsmoflex_test COMMAND 3dsmoflex_test)
        if(ROM3DS_ENABLE_MOBICLIP)
            add_executable(3dsmobiclip_test tests/3dsmobiclip_test.c)
            target_link_libraries(3dsmobiclip_test PRIVATE 3dsrom::mobiclip)
            add_test(NAME 3dsmobiclip_test COMMAND 3dsmobiclip_test)
            set_tests_properties(3dsmobiclip_test PROPERTIES SKIP_RETURN_CODE 77)
            add_executable(video_export_test tests/video_export_test.c)
            target_link_libraries(video_export_test PRIVATE 3dsrom::mobiclip PkgConfig::FFMPEG_MUX)
        endif()
        add_executable(3dsmsbt_test tests/3dsmsbt_test.c)
        target_link_libraries(3dsmsbt_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dsmsbt_test COMMAND 3dsmsbt_test)
        add_executable(3dscsar_test tests/3dscsar_test.c)
        target_link_libraries(3dscsar_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dscsar_test COMMAND 3dscsar_test)
        add_executable(3dscfnt_test tests/3dscfnt_test.c)
        target_link_libraries(3dscfnt_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dscfnt_test COMMAND 3dscfnt_test)
        add_executable(3dssmdh_test tests/3dssmdh_test.c)
        target_link_libraries(3dssmdh_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dssmdh_test COMMAND 3dssmdh_test)
        add_executable(3dscmdl_test tests/3dscmdl_test.c)
        target_link_libraries(3dscmdl_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dscmdl_test COMMAND 3dscmdl_test)
        add_executable(3dsgltf_test tests/3dsgltf_test.c)
        target_link_libraries(3dsgltf_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dsgltf_test COMMAND 3dsgltf_test)
        add_executable(3dscanm_test tests/3dscanm_test.c)
        target_link_libraries(3dscanm_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dscanm_test COMMAND 3dscanm_test)
        add_executable(3dspose_test tests/3dspose_test.c)
        target_link_libraries(3dspose_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dspose_test COMMAND 3dspose_test)
        add_executable(3dsarc_test tests/3dsarc_test.c)
        target_link_libraries(3dsarc_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dsarc_test COMMAND 3dsarc_test)
        add_test(NAME viewer_cli_test
            COMMAND ${CMAKE_COMMAND}
                -DVIEWER=$<TARGET_FILE:3dsrom-viewer>
                -DFIXTURE_GENERATOR=$<TARGET_FILE:3dsrom_test>
                -DVIDEO_ENABLED=${ROM3DS_ENABLE_MOBICLIP}
                -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/viewer_cli_test.cmake)
        if(ROM3DS_ENABLE_MOBICLIP)
            add_test(NAME viewer_video_export_test
                COMMAND ${CMAKE_COMMAND}
                    -DVIEWER=$<TARGET_FILE:3dsrom-viewer>
                    -DVERIFY=$<TARGET_FILE:video_export_test>
                    -DFIXTURE_GENERATOR=$<TARGET_FILE:3dsrom_test>
                    -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/viewer_video_export_test.cmake)
        endif()
    endif()
endif()
