add_executable(3dsrom-viewer main.c)
target_link_libraries(3dsrom-viewer PRIVATE 3dsrom::3dsrom)
