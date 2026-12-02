if(NOT DEFINED ENV{TV_AI_RUNTIME} OR NOT DEFINED ENV{TV_AI_MODELS})
    message("AI runtime not configured; set TV_AI_RUNTIME and TV_AI_MODELS to run the real integration test.")
    return()
endif()
set(cache "${BINARY_DIR}/ai-texture-test-cache")
file(MAKE_DIRECTORY "${cache}")
file(REMOVE "${BINARY_DIR}/enhanced-textures.bmp" "${BINARY_DIR}/original-textures.bmp")
file(GLOB old_cache "${cache}/ai-clearreality-*.bin" "${cache}/textures-ai.cfg" "${cache}/ai-consent.cfg" "${cache}/ai-inference.log")
if(old_cache)
    file(REMOVE ${old_cache})
endif()
file(WRITE "${cache}/ai-consent.cfg" "ai-x4plus\n")
file(WRITE "${cache}/textures-ai.cfg" "ai-x4plus\n")

execute_process(
    COMMAND "${VIEWER}" --texture-cache "${cache}" --check-menu --test-mode --no-sound
    WORKING_DIRECTORY "${SOURCE_DIR}" RESULT_VARIABLE result OUTPUT_VARIABLE first ERROR_VARIABLE errors
    TIMEOUT 900)
if(NOT result EQUAL 0 OR NOT first MATCHES "Vulkan AI textures:"
   OR errors MATCHES "(AI|Enhanced) textures unavailable|Cannot create AI/indexed texture")
    message(FATAL_ERROR "First-launch texture preparation/menu test failed (${result}):\n${first}\n${errors}")
endif()
file(READ "${cache}/textures-ai.cfg" settings)
if(NOT settings STREQUAL "ai-clearreality\n")
    message(FATAL_ERROR "Original/Enhanced menu toggle did not persist its restored setting")
endif()
file(GLOB before "${cache}/ai-clearreality-*.bin")
if(NOT before)
    message(FATAL_ERROR "Real AI inference did not populate the RGB cache")
endif()
file(SIZE "${cache}/ai-inference.log" log_size)

execute_process(
    COMMAND "${VIEWER}" --texture-cache "${cache}" --output "${BINARY_DIR}/enhanced-textures.bmp" --no-sound
    WORKING_DIRECTORY "${SOURCE_DIR}" RESULT_VARIABLE result OUTPUT_VARIABLE second ERROR_VARIABLE errors
    TIMEOUT 60)
file(SIZE "${cache}/ai-inference.log" warm_log_size)
if(NOT result EQUAL 0 OR NOT warm_log_size EQUAL log_size
   OR errors MATCHES "(AI|Enhanced) textures unavailable|Cannot create AI/indexed texture")
    message(FATAL_ERROR "Warm texture cache unnecessarily dispatched Vulkan or failed (${result}):\n${second}\n${errors}")
endif()
file(WRITE "${cache}/textures-ai.cfg" "original\n")
execute_process(
    COMMAND "${VIEWER}" --texture-cache "${cache}" --output "${BINARY_DIR}/original-textures.bmp" --no-sound
    WORKING_DIRECTORY "${SOURCE_DIR}" RESULT_VARIABLE result OUTPUT_VARIABLE third ERROR_VARIABLE errors
    TIMEOUT 60)
file(SIZE "${cache}/ai-inference.log" original_log_size)
if(NOT result EQUAL 0 OR NOT original_log_size EQUAL warm_log_size
   OR errors MATCHES "(AI|Enhanced) textures unavailable|Cannot create AI/indexed texture")
    message(FATAL_ERROR "Original-mode render failed or unexpectedly ran AI (${result}):\n${third}\n${errors}")
endif()
file(SHA256 "${BINARY_DIR}/enhanced-textures.bmp" ai_hash)
file(SHA256 "${BINARY_DIR}/original-textures.bmp" original_hash)
if(ai_hash STREQUAL original_hash)
    message(FATAL_ERROR "AI and Original produced identical gameplay captures")
endif()
file(GLOB generated "${cache}/ai-clearreality-*.bin" "${cache}/textures-ai.cfg" "${cache}/ai-consent.cfg" "${cache}/ai-inference.log")
file(REMOVE ${generated})
