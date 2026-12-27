# --==:: N Language. ::==--
# Module: N -> Tests -> E2E -> check_release_defaults

file(MAKE_DIRECTORY "${WORK}")
set(object "${WORK}/test.o")
file(REMOVE "${object}")
set(leak "${WORK}/leak.n")
file(WRITE "${leak}" [=[
@extern { dot malloc(size: usize) -> int*; };
dot main() -> sout {
    var data: int* = malloc(4);
    if (data == null) { return 1; };
    data[0] = 42;
    return 0;
};
]=])

execute_process(COMMAND "${NLANG}" -c -o "${object}" "${leak}"
    RESULT_VARIABLE result ERROR_VARIABLE error OUTPUT_QUIET)
if(result EQUAL 0 OR EXISTS "${object}" OR NOT error MATCHES "Error \\[7:02:09\\]")
    message(FATAL_ERROR "ACEC must reject a definite leak by default\n${error}")
endif()

execute_process(COMMAND "${NLANG}" --no-acec -c -o "${object}" "${leak}"
    RESULT_VARIABLE result ERROR_VARIABLE error OUTPUT_QUIET)
if(NOT result EQUAL 0 OR NOT EXISTS "${object}")
    message(FATAL_ERROR "--no-acec must skip the LLVM safety pass\n${error}")
endif()

string(ASCII 27 escape)
foreach(mode always never)
    execute_process(COMMAND "${NLANG}" "--color=${mode}" --bad-option
        RESULT_VARIABLE result ERROR_VARIABLE error OUTPUT_QUIET)
    if(NOT result EQUAL 2 OR NOT error MATCHES "Error \\[6:04:02\\]")
        message(FATAL_ERROR "CLI error lacks its diagnostic identifier\n${error}")
    endif()
    string(FIND "${error}" "${escape}[91m" position)
    if((mode STREQUAL "always" AND position EQUAL -1) OR (mode STREQUAL "never" AND NOT position EQUAL -1))
        message(FATAL_ERROR "Incorrect palette for --color=${mode}\n${error}")
    endif()
endforeach()
