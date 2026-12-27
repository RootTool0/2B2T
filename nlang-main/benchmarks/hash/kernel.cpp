// --==:: N Language. ::==--
// Module: N -> Benchmarks -> hash -> kernel -> Cpp

BENCHMARK long long kernel(long long seed) {
    std::uint32_t hash = 2166136261u;
    for (int i = 0; i < 15000000; ++i) {
        seed = next(seed);
        hash = (hash ^ (seed & 255)) * 16777619u;
    }
    return hash;
}
