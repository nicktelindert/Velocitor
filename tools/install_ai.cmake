cmake_minimum_required(VERSION 3.16)

if(NOT UNIX OR NOT DEFINED ARCHIVE OR NOT DEFINED DESTINATION)
    message(FATAL_ERROR "Usage: cmake -DARCHIVE=/path/to/upscayl-bin-20251207-174704-linux.zip -DPNNX=/path/to/pnnx -DDESTINATION=/path/to/texture-cache -P tools/install_ai.cmake")
endif()
get_filename_component(ARCHIVE "${ARCHIVE}" ABSOLUTE)
get_filename_component(DESTINATION "${DESTINATION}" ABSOLUTE)
if(EXISTS "${DESTINATION}/ai-clearreality")
    message(FATAL_ERROR "AI installation already exists at ${DESTINATION}/ai-clearreality; it was not overwritten.")
endif()
if(NOT DEFINED PNNX)
    find_program(PNNX pnnx)
endif()
if(NOT PNNX OR NOT EXISTS "${PNNX}")
    message(FATAL_ERROR "A recent pnnx with ONNX support is required (tested: 20261020). See README.")
endif()
file(SHA256 "${ARCHIVE}" checksum)
if(NOT checksum STREQUAL "a9fab3c770b62f2b7a35d8d6d61eb4e8b3aef79128b665c919d080b85a2292f2")
    message(FATAL_ERROR "Not the supported official Upscayl 20251207-174704 Linux bundle (SHA-256 mismatch).")
endif()
string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef suffix)
set(stage "${DESTINATION}/ai-install-${suffix}")
set(bundle "upscayl-bin-20251207-174704-linux")
set(revision "6bfd32e08342ad5d8ae5ac2fd6629a72d525c76e")
set(author "https://huggingface.co/Kim2091/ClearRealityV1")
file(MAKE_DIRECTORY "${stage}/models")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar xf "${ARCHIVE}" --
    "${bundle}/upscayl-bin" "${bundle}/LICENSE"
    WORKING_DIRECTORY "${stage}" RESULT_VARIABLE extracted)
if(NOT extracted EQUAL 0)
    message(FATAL_ERROR "Cannot extract AI runtime. Inspect ${stage}; no existing installation was changed.")
endif()
file(RENAME "${stage}/${bundle}/upscayl-bin" "${stage}/upscayl-bin")
file(RENAME "${stage}/${bundle}/LICENSE" "${stage}/LICENSE")
file(REMOVE_RECURSE "${stage}/${bundle}")

file(DOWNLOAD "${author}/resolve/${revision}/ONNX/fp32/4x-ClearRealityV1-fp32-opset17.onnx"
    "${stage}/clear.onnx" TLS_VERIFY ON
    EXPECTED_HASH SHA256=bbce9d5a653281cfae07788d620bd4ec45712709bdf6349a06a893159efd97ce)
file(DOWNLOAD "${author}/raw/${revision}/README.md"
    "${stage}/ClearReality-MODEL-CARD.md" TLS_VERIFY ON
    EXPECTED_HASH SHA256=c4e150bade6328b55f539dcd359a5b5bff6b72959ab77eeec028ccdf40eda09c)
file(DOWNLOAD "https://raw.githubusercontent.com/spdx/license-list-data/v3.26.0/text/Apache-2.0.txt"
    "${stage}/ClearReality-LICENSE" TLS_VERIFY ON
    EXPECTED_HASH SHA256=074e6e32c86a4c0ef8b3ed25b721ca23aca83df277cd88106ef7177c354615ff)

execute_process(COMMAND "${PNNX}" clear.onnx "inputshape=[1,3,64,64]" "inputshape2=[1,3,128,128]"
    WORKING_DIRECTORY "${stage}" RESULT_VARIABLE converted
    OUTPUT_FILE "${stage}/conversion.log" ERROR_FILE "${stage}/conversion-errors.log")
if(NOT converted EQUAL 0 OR NOT EXISTS "${stage}/clear.ncnn.param" OR NOT EXISTS "${stage}/clear.ncnn.bin")
    message(FATAL_ERROR "ClearReality conversion failed (${converted}); inspect logs in ${stage}.")
endif()
file(READ "${stage}/clear.ncnn.param" parameters)
string(REGEX REPLACE "(^|[ \n])in0([ \n]|$)" "\\1data\\2" parameters "${parameters}")
string(REGEX REPLACE "(^|[ \n])out0([ \n]|$)" "\\1output\\2" parameters "${parameters}")
file(WRITE "${stage}/models/clearreality-v1.param" "${parameters}")
file(RENAME "${stage}/clear.ncnn.bin" "${stage}/models/clearreality-v1.bin")
file(WRITE "${stage}/PROVENANCE.txt"
    "ClearRealityV1 Normal, Kim2091: ${author}/tree/${revision}\n"
    "Author model card declares Apache-2.0; OpenModelDB lists a conflicting license. Clarify before redistribution.\n"
    "Converted from the pinned fp32 opset17 ONNX using pnnx (tested 20261020), default fp16 NCNN weights.\n"
    "NCNN blobs renamed in0 -> data, out0 -> output for Upscayl. No weight edits.\n"
    "Runtime source and AGPL-3.0 license: https://github.com/upscayl/upscayl-ncnn/tree/20251207-174704\n"
    "Runtime release: https://github.com/upscayl/upscayl-ncnn/releases/tag/20251207-174704\n")
execute_process(COMMAND chmod 700 "${stage}/upscayl-bin" RESULT_VARIABLE permissions)
if(NOT permissions EQUAL 0)
    message(FATAL_ERROR "Cannot set runtime permissions at ${stage}.")
endif()
file(RENAME "${stage}" "${DESTINATION}/ai-clearreality")
message(STATUS "Installed ClearRealityV1, Upscayl and provenance at ${DESTINATION}/ai-clearreality")
message(STATUS "An existing ai/ installation and its caches were left untouched.")
message(STATUS "No game data or texture preference was changed. The game will ask before running AI.")
