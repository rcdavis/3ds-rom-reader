cmake_minimum_required(VERSION 3.14)
project(3ds_rom_reader VERSION 0.1.0 LANGUAGES C)

add_subdirectory(lib)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    include(CTest)
    if(BUILD_TESTING)
        add_executable(3dsrom_test tests/3dsrom_test.c)
        target_link_libraries(3dsrom_test PRIVATE 3dsrom::3dsrom)
        add_test(NAME 3dsrom_test COMMAND 3dsrom_test)
    endif()
endif()
