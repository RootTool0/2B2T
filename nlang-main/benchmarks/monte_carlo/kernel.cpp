// --==:: N Language. ::==--
// Module: N -> Benchmarks -> monte_carlo -> kernel -> Cpp

BENCHMARK long long kernel(long long seed) {
    long long hits = 0;
    for (int i = 0; i < 10000000; ++i) {
        seed = next(seed);
        double x = seed / 2147483648.0;
        seed = next(seed);
        double y = seed / 2147483648.0;
        hits += (x * x + y * y <= 1.0);
    }
    return hits;
}
