cmake_minimum_required(VERSION 3.16)
project(TerminalVelocity C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_compile_definitions(_POSIX_C_SOURCE=200809L)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2>=2.0.18)

add_library(tvdata
    src/pod.c
    src/terrain.c
    src/vox.c
)

target_include_directories(tvdata PUBLIC src)

enable_testing()

add_executable(tvformat_test tests/tvformat_test.c)
target_link_libraries(tvformat_test PRIVATE tvdata)
add_test(NAME tvformat_test COMMAND tvformat_test)
add_executable(terrain_test tests/terrain_test.c)
target_link_libraries(terrain_test PRIVATE tvdata)
add_test(NAME terrain_test COMMAND terrain_test)
if(EXISTS "${CMAKE_SOURCE_DIR}/TV/CDROM.POD" AND EXISTS "${CMAKE_SOURCE_DIR}/TV/STARTUP.POD"
   AND EXISTS "${CMAKE_SOURCE_DIR}/TV/SHARE.VOX")
    add_test(NAME tvformat_real_data COMMAND tvformat_test --real-data)
    set_tests_properties(tvformat_real_data PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
endif()
set_tests_properties(tvformat_test PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

add_executable(terrain_viewer src/terrain_viewer.c)
target_link_libraries(terrain_viewer PRIVATE tvdata PkgConfig::SDL2)
if(EXISTS "${CMAKE_SOURCE_DIR}/TV/CDROM.POD")
    add_test(NAME terrain_render COMMAND terrain_viewer --check)
    set_tests_properties(terrain_render PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        ENVIRONMENT "SDL_VIDEODRIVER=dummy")
endif()
