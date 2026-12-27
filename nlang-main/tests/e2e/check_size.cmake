# --==:: N Language. ::==--
# Module: N -> Tests -> E2E -> check_size

if(NOT DEFINED NLANG OR NOT DEFINED SOURCE OR NOT DEFINED EXE OR NOT DEFINED EXPECTED OR NOT DEFINED MAXSIZE)
    message(FATAL_ERROR "NLANG, SOURCE, EXE, EXPECTED and MAXSIZE must be defined")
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
    RESULT_VARIABLE run_result)

if(NOT run_result EQUAL EXPECTED)
    message(FATAL_ERROR
        "expected exit code ${EXPECTED}, got ${run_result}")
endif()

file(SIZE "${EXE}" exe_size)
if(exe_size GREATER MAXSIZE)
    message(FATAL_ERROR
        "executable is ${exe_size} bytes, expected at most ${MAXSIZE}")
endif()
