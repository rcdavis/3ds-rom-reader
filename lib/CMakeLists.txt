add_library(3dsrom STATIC src/3dsrom.c src/3dsbctex.c src/3dsarc.c src/3dsbcres.c src/3dsbcstm.c src/3dsmsbt.c src/3dscsar.c src/3dscfnt.c src/3dssmdh.c src/3dscmdl.c src/3dscanm.c src/3dspose.c src/3dsmoflex.c)
add_library(3dsrom::3dsrom ALIAS 3dsrom)
target_include_directories(3dsrom PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(3dsrom PUBLIC c_std_99)

if(NOT WIN32)
    target_compile_definitions(3dsrom PRIVATE _FILE_OFFSET_BITS=64 _POSIX_C_SOURCE=200809L)
endif()

if(UNIX)
    target_link_libraries(3dsrom PUBLIC m)
endif()
