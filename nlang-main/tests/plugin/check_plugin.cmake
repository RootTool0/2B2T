# --==:: N Language. ::==--
# Module: N -> Tests -> Plugin -> check_plugin

file(MAKE_DIRECTORY "${WORK}")
file(WRITE "${WORK}/module.n" [=[
dot imported() -> int { return @!twice(double_it(5)); };
]=])
file(WRITE "${WORK}/program.n" [=[
@add("module");
namespace ordinary {
    dot double_it(value: int) -> int { return value; };
};
dot main() -> sout {
    // @twice() is a comment, and double_it() below is a string.
    var text = "double_it()";
    return imported() + @twice((4 + 6)) + ordinary::double_it(2);
};
]=])

get_filename_component(plugin_dir "${PLUGIN}" DIRECTORY)
execute_process(COMMAND "${NLANG}" -P "${plugin_dir}" -p nlang_test_plugin
    -p "${PLUGIN}" --run -o "${WORK}/program.exe" "${WORK}/program.n"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 42)
    message(FATAL_ERROR "Expected plugin program to return 42, got ${status}\n${output}\n${error}")
endif()

execute_process(COMMAND "${NLANG}" -P "${PLUGIN}" --check "${WORK}/program.n"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Direct -P plugin load failed\n${output}\n${error}")
endif()

file(WRITE "${WORK}/invalid.n" "dot main() -> sout { return @twice(); };\n")
execute_process(COMMAND "${NLANG}" --check -p "${PLUGIN}" "${WORK}/invalid.n"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 1 OR NOT error MATCHES "6:05:02.*twice expects an expression")
    message(FATAL_ERROR "Expected plugin source diagnostic\n${output}\n${error}")
endif()

execute_process(COMMAND "${NLANG}" --check -p "${BAD_PLUGIN}" "${WORK}/program.n"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 2 OR NOT error MATCHES "6:05:01.*incompatible nbindapi ABI")
    message(FATAL_ERROR "Expected plugin ABI diagnostic\n${output}\n${error}")
endif()
