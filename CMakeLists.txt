cmake_minimum_required(VERSION 3.16)
project(TerminalVelocity C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_compile_definitions(_POSIX_C_SOURCE=200809L)

add_library(tvdata
    src/pod.c
    src/vox.c
)

target_include_directories(tvdata PUBLIC src)

enable_testing()

add_executable(tvformat_test tests/tvformat_test.c)
target_link_libraries(tvformat_test PRIVATE tvdata)
add_test(NAME tvformat_test COMMAND tvformat_test)
set_tests_properties(tvformat_test PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
