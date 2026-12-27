// --==:: N Language. ::==--
// Module: N -> Benchmarks -> integer -> kernel -> Cpp

BENCHMARK long long kernel(long long seed) {
    long long sum = 0;
    for (int i = 0; i < 30000000; ++i) {
        seed = next(seed);
        sum += seed;
    }
    return sum;
}
