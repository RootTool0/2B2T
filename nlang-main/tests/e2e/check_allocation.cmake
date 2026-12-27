# Simulate an allocation failure without exhausting host memory.
file(MAKE_DIRECTORY "${WORK}")
file(WRITE "${WORK}/failure.n" [=[
@add("bsc/mem");

dot main() -> sout {
    var a: string = "Ne";
    var b: string = "ru";
    var name: char* = a + b;
    if (name != null || (name + b) != null) { return 1; };
    if (mem::zalloc(16) != null) { return 2; };
    if (('x' * 3) != null) { return 3; };
    if ((13 -> char*) != null) { return 4; };
    return 0;
};
]=])
file(WRITE "${WORK}/allocator.c" [=[
#include <stddef.h>
void *__wrap_malloc(size_t bytes) { (void)bytes; return NULL; }
]=])
execute_process(COMMAND "${NLANG}" -c "${WORK}/failure.n" -o "${WORK}/failure.o"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CC}" "${WORK}/failure.o" "${WORK}/allocator.c" -Wl,--wrap=malloc -o "${WORK}/failure"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${WORK}/failure" COMMAND_ERROR_IS_FATAL ANY)
