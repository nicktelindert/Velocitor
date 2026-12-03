string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef suffix)
set(output "${OUTPUT_DIR}/recording-format-${suffix}.webm")
if(EXISTS "${output}")
    message(FATAL_ERROR "Recording test output already exists: ${output}")
endif()

execute_process(COMMAND "${RECORDER}" "${output}" RESULT_VARIABLE recorded)
if(NOT recorded EQUAL 0)
    message(FATAL_ERROR "Recording test failed: ${recorded}")
endif()
execute_process(COMMAND "${FFPROBE}" -v error
    -show_entries "stream=codec_name,codec_type,width,height,r_frame_rate,sample_rate,channels:format=format_name"
    -of flat "${output}" RESULT_VARIABLE probed OUTPUT_VARIABLE metadata ERROR_VARIABLE error)
file(REMOVE "${output}")
if(NOT probed EQUAL 0)
    message(FATAL_ERROR "Cannot inspect recording: ${error}")
endif()
foreach(expected
        "codec_name=\"vp9\"" "codec_type=\"video\"" "width=160" "height=120"
        "r_frame_rate=\"60/1\"" "codec_name=\"opus\"" "codec_type=\"audio\""
        "sample_rate=\"48000\"" "channels=2" "format_name=\"matroska,webm\"")
    string(FIND "${metadata}" "${expected}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "Missing ${expected} in recording metadata:\n${metadata}")
    endif()
endforeach()
