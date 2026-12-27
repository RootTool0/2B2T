# --==:: N Language. ::==--
# Module: N -> Tests -> E2E -> check_exit

if(NOT DEFINED NLANG OR NOT DEFINED SOURCE OR NOT DEFINED EXE OR NOT DEFINED EXPECTED)
    message(FATAL_ERROR "NLANG, SOURCE, EXE and EXPECTED must be defined")
endif()

execute_process(
    COMMAND "${NLANG}" -o "${EXE}" "${SOURCE}"
    RESULT_VARIABLE compile_result
    OUTPUT_VARIABLE compile_out
    ERROR_VARIABLE compile_err)

if(NOT compile_result EQUAL 0)
    message(FATAL_ERROR
        "compilation failed (${compile_result})\n${compile_out}\n${compile_err}")
endif()

execute_process(
    COMMAND "${EXE}"
    RESULT_VARIABLE run_result
    OUTPUT_VARIABLE run_output)

if(NOT run_result EQUAL EXPECTED)
    message(FATAL_ERROR
        "expected exit code ${EXPECTED}, got ${run_result}")
endif()

if(DEFINED EXPECTED_OUTPUT AND NOT run_output STREQUAL EXPECTED_OUTPUT)
    message(FATAL_ERROR "expected output [${EXPECTED_OUTPUT}], got [${run_output}]")
endif()
