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
        add_executable(3dsmsbt_test tests/3dsmsbt_test.c)
        target_link_libraries(3dsmsbt_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dsmsbt_test COMMAND 3dsmsbt_test)
        add_executable(3dscsar_test tests/3dscsar_test.c)
        target_link_libraries(3dscsar_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dscsar_test COMMAND 3dscsar_test)
        add_executable(3dscfnt_test tests/3dscfnt_test.c)
        target_link_libraries(3dscfnt_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dscfnt_test COMMAND 3dscfnt_test)
        add_executable(3dsarc_test tests/3dsarc_test.c)
        target_link_libraries(3dsarc_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dsarc_test COMMAND 3dsarc_test)
        add_test(NAME viewer_cli_test
            COMMAND ${CMAKE_COMMAND}
                -DVIEWER=$<TARGET_FILE:3dsrom-viewer>
                -DFIXTURE_GENERATOR=$<TARGET_FILE:3dsrom_test>
                -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/viewer_cli_test.cmake)
    endif()
endif()
