# --==:: N Language. ::==--
# Module: N -> Tests -> E2E -> check_modules

file(MAKE_DIRECTORY "${WORK}")

file(WRITE "${WORK}/named.n" [=[
var counter: int = 0;
dot private_helper() -> int {
    counter = counter + 1;
    return counter;
};
dot value() -> int { return private_helper(); };
dot value(offset: int) -> int { return private_helper() + offset; };
form Pair { var a: int, var b: int };
namespace nested {
    dot read() -> int { return 21; };
};
@export("package") { value(); Pair; nested; };
]=])

file(WRITE "${WORK}/unnamed.n" [=[
dot scale(x: int) -> int { return x * 10; };
@export { scale(); };
]=])

file(WRITE "${WORK}/unrestricted.n" [=[
dot identity(x: int) -> int { return x; };
]=])

file(WRITE "${WORK}/main.n" [=[
@add("named");
const local var {
    alternate = @add("./named.n"),
    default_surface = @add("named")
};
@del(default_surface);
const local var { default_surface = @add("unrestricted") };
@add("unnamed");
dot main() -> sout {
    var pair: alternate::Pair;
    pair.a = package::value();
    pair.b = alternate::value(8);
    return scale(pair.a) + pair.b + package::nested::read() + default_surface::identity(1);
};
]=])

execute_process(COMMAND "${NLANG}" --run -o "${WORK}/main.exe" "${WORK}/main.n"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT result EQUAL 42)
    message(FATAL_ERROR "Module aliases, exports or shared state failed\n${output}\n${error}")
endif()

function(check_diagnostic name code)
    file(WRITE "${WORK}/${name}.n" "${ARGN}")
    execute_process(COMMAND "${NLANG}" --check "${WORK}/${name}.n"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT result EQUAL 1 OR NOT error MATCHES "Error \\[6:03:${code}\\]")
        message(FATAL_ERROR "Expected module diagnostic 6:03:${code} in ${name}\n${output}\n${error}")
    endif()
endfunction()

check_diagnostic(nul_path "01" [=[
@add("named\0.n");
]=])
check_diagnostic(private "07" [=[
@add("named");
dot main() -> sout { return package::private_helper(); };
]=])
check_diagnostic(private_dot "07" [=[
const local var { alternate = @add("named") };
dot main() -> sout { return alternate.private_helper(); };
]=])
check_diagnostic(unknown_member "07" [=[
@add("named");
dot main() -> sout { return package::unknown(); };
]=])
check_diagnostic(unknown_dot_member "07" [=[
@add("named");
dot main() -> sout { return package.nested.unknown(); };
]=])
check_diagnostic(unknown_export "06" [=[
@export { absent(); };
]=])
check_diagnostic(duplicate_export "05" [=[
@export {};
@export {};
]=])
check_diagnostic(duplicate_alias "08" [=[
var { duplicate = @add("named"), duplicate = @add("unnamed") };
]=])

file(WRITE "${WORK}/cycle_peer.n" [=[
@add("cycle");
]=])
check_diagnostic(cycle "09" [=[
@add("cycle_peer");
]=])

# The working directory is deliberately inside the entry module's tree.
file(MAKE_DIRECTORY "${WORK}/project")
file(WRITE "${WORK}/project/main.n" [=[@add("../named");]=])
execute_process(COMMAND "${NLANG}" --check main.n WORKING_DIRECTORY "${WORK}/project"
    RESULT_VARIABLE result ERROR_VARIABLE error)
if(NOT result EQUAL 1 OR NOT error MATCHES "6:03:10")
    message(FATAL_ERROR "Expected an import root diagnostic, got ${result} ${error}")
endif()
execute_process(COMMAND "${NLANG}" --check -I "${WORK}" main.n WORKING_DIRECTORY "${WORK}/project"
    COMMAND_ERROR_IS_FATAL ANY)

foreach(index RANGE 1 128)
    math(EXPR next "${index} + 1")
    file(WRITE "${WORK}/level${index}.n" "@add(\"level${next}\");")
endforeach()
file(WRITE "${WORK}/level129.n" "var value = 42;")
check_diagnostic(deep_import "11" [=[@add("level1");]=])
