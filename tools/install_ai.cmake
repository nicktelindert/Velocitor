cmake_minimum_required(VERSION 3.16)

if(NOT UNIX OR NOT DEFINED ARCHIVE OR NOT DEFINED DESTINATION)
    message(FATAL_ERROR "Usage: cmake -DARCHIVE=/path/to/realesrgan-ncnn-vulkan-20220424-ubuntu.zip -DDESTINATION=/path/to/texture-cache -P tools/install_ai.cmake")
endif()
get_filename_component(ARCHIVE "${ARCHIVE}" ABSOLUTE)
get_filename_component(DESTINATION "${DESTINATION}" ABSOLUTE)
if(EXISTS "${DESTINATION}/ai")
    message(FATAL_ERROR "AI installation already exists at ${DESTINATION}/ai; it was not overwritten.")
endif()
file(SHA256 "${ARCHIVE}" checksum)
if(NOT checksum STREQUAL "e5aa6eb131234b87c0c51f82b89390f5e3e642b7b70f2b9bbe95b6a285a40c96")
    message(FATAL_ERROR "Not the supported official 20220424 Linux x86_64 bundle (SHA-256 mismatch).")
endif()
string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef suffix)
set(stage "${DESTINATION}/ai-install-${suffix}")
file(MAKE_DIRECTORY "${stage}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar xf "${ARCHIVE}" --
    realesrgan-ncnn-vulkan models/realesrgan-x4plus.bin models/realesrgan-x4plus.param
    WORKING_DIRECTORY "${stage}" RESULT_VARIABLE extracted)
if(NOT extracted EQUAL 0)
    message(FATAL_ERROR "Cannot extract AI runtime. Inspect ${stage}; no existing installation was changed.")
endif()
file(DOWNLOAD "https://raw.githubusercontent.com/xinntao/Real-ESRGAN-ncnn-vulkan/master/LICENSE"
    "${stage}/LICENSE" TLS_VERIFY ON
    EXPECTED_HASH SHA256=5abb941454de437b0e90d78dcb72e3688f74e14bcd4e24393273cb5cd0e9c937)
file(DOWNLOAD "https://raw.githubusercontent.com/xinntao/Real-ESRGAN/master/LICENSE"
    "${stage}/Real-ESRGAN-LICENSE" TLS_VERIFY ON
    EXPECTED_HASH SHA256=4a699ec4863d96a91fc265948a0c90033f7e8735d515524dcf3444736406e0c2)
execute_process(COMMAND chmod 700 "${stage}/realesrgan-ncnn-vulkan" RESULT_VARIABLE permissions)
if(NOT permissions EQUAL 0)
    message(FATAL_ERROR "Cannot set runtime permissions at ${stage}.")
endif()
file(RENAME "${stage}" "${DESTINATION}/ai")
message(STATUS "Installed x4plus and license notices at ${DESTINATION}/ai")
message(STATUS "No game data or texture preference was changed. The game will ask before running AI.")
