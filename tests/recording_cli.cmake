execute_process(COMMAND "${VELOCITOR}" --record recording-test.webm --level ARTIC.LVL
    --pod /nonexistent-velocitor-recording-test/CDROM.POD
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 5)
if(result EQUAL 0 OR NOT output MATCHES "Loading level: ARTIC.LVL")
    message(FATAL_ERROR "Manual recording did not reach level loading: ${result}\n${output}\n${error}")
endif()

execute_process(COMMAND "${VELOCITOR}" --record recording-test.webm --no-sound
    RESULT_VARIABLE result ERROR_VARIABLE error TIMEOUT 5)
if(result EQUAL 0 OR NOT error MATCHES "--record requires enabled audio")
    message(FATAL_ERROR "Recording without sound was not rejected: ${result}\n${error}")
endif()

execute_process(COMMAND "${VELOCITOR}" --record recording-test.webm --check-startup
    RESULT_VARIABLE result ERROR_VARIABLE error TIMEOUT 5)
if(result EQUAL 0 OR NOT error MATCHES "--record cannot be combined with standalone checks")
    message(FATAL_ERROR "Recording with a standalone check was not rejected: ${result}\n${error}")
endif()
