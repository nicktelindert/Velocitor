foreach(option --test-mode --testmode --smooth-terrain --no-terrain-buffer --check-terrain-buffer --pilot --record)
    execute_process(COMMAND "${VELOCITOR}" "${option}"
        RESULT_VARIABLE result ERROR_VARIABLE error TIMEOUT 5)
    if(result EQUAL 0 OR NOT error MATCHES "Unknown option: ${option}")
        message(FATAL_ERROR "Release did not reject ${option} as an unknown option: ${result}\n${error}")
    endif()
endforeach()
