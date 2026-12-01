set(cache "${BINARY_DIR}/enhanced-texture-test-cache")
file(MAKE_DIRECTORY "${cache}")
file(GLOB old_cache "${cache}/scale4-v1-*.bin" "${cache}/textures.cfg")
if(old_cache)
    file(REMOVE ${old_cache})
endif()

execute_process(
    COMMAND "${VIEWER}" --texture-cache "${cache}" --check-menu --test-mode --no-sound
    WORKING_DIRECTORY "${SOURCE_DIR}" RESULT_VARIABLE result OUTPUT_VARIABLE first ERROR_VARIABLE errors
    TIMEOUT 120)
if(NOT result EQUAL 0 OR NOT first MATCHES "Vulkan texture upscaler:")
    message(FATAL_ERROR "First-launch texture preparation/menu test failed (${result}):\n${first}\n${errors}")
endif()
file(READ "${cache}/textures.cfg" settings)
if(NOT settings STREQUAL "enhanced\n")
    message(FATAL_ERROR "Original/Enhanced menu toggle did not persist its restored setting")
endif()

execute_process(
    COMMAND "${VIEWER}" --texture-cache "${cache}" --output "${BINARY_DIR}/enhanced-textures.bmp" --no-sound
    WORKING_DIRECTORY "${SOURCE_DIR}" RESULT_VARIABLE result OUTPUT_VARIABLE second ERROR_VARIABLE errors
    TIMEOUT 60)
if(NOT result EQUAL 0 OR second MATCHES "Vulkan texture upscaler:")
    message(FATAL_ERROR "Warm texture cache unnecessarily dispatched Vulkan or failed (${result}):\n${second}\n${errors}")
endif()
file(GLOB generated "${cache}/scale4-v1-*.bin" "${cache}/textures.cfg")
file(REMOVE ${generated})
