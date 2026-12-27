// --==:: N Language. ::==--
// Module: N -> Benchmarks -> common -> main -> Cpp

#include <cstdio>

int main() {
    auto result = kernel(std::getchar());
    std::printf("%d %d\n", int(result >> 32), std::int32_t(result));
}
