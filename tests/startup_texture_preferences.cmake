string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef suffix)
set(directory "${BINARY_DIR}/startup-texture-preferences-${suffix}")
if(EXISTS "${directory}")
    message(FATAL_ERROR "Test directory already exists: ${directory}")
endif()
file(MAKE_DIRECTORY "${directory}")
set(command "${CMAKE_COMMAND}" -E env
    "XDG_DATA_HOME=${directory}" "TV_AI_RUNTIME=${directory}/missing-runtime"
    "TV_AI_MODELS=${directory}/missing-models" "SDL_VIDEO_DRIVER=dummy"
    "SDL_AUDIO_DRIVER=dummy" "${VIEWER}" ${STARTUP_OPTION} --check-startup --no-sound --no-music)
execute_process(
    COMMAND ${command}
    WORKING_DIRECTORY "${SOURCE_DIR}" RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error
    TIMEOUT 15)
if(NOT result EQUAL 0 OR NOT output MATCHES "AI runtime not installed; using Original textures"
    OR NOT output MATCHES "Normal startup reached the main menu")
    file(REMOVE_RECURSE "${directory}")
    message(FATAL_ERROR "Startup did not initialize normal texture preferences (${result}):\n${output}\n${error}")
endif()

file(WRITE "${directory}/Velocitor/Velocitor/textures-ai.cfg" "ai-clearreality\n")
execute_process(
    COMMAND ${command}
    WORKING_DIRECTORY "${SOURCE_DIR}" RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error
    TIMEOUT 15)
file(REMOVE_RECURSE "${directory}")
if(NOT result EQUAL 1 OR NOT error MATCHES "Previously configured AI runtime is missing")
    message(FATAL_ERROR "Startup did not read the saved Enhanced preference (${result}):\n${output}\n${error}")
endif()
