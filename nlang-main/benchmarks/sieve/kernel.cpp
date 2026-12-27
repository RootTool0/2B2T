// --==:: N Language. ::==--
// Module: N -> Benchmarks -> sieve -> kernel -> Cpp

BENCHMARK long long kernel(long long seed) {
    long long primes = 0;
    for (int i = 0; i < 120; ++i) {
        std::uint8_t composite[65536] = {};
        std::intptr_t limit = 65000 + seed + i;
        for (std::intptr_t p = 2; p <= limit; ++p) {
            if (!composite[p]) {
                ++primes;
                for (std::intptr_t j = p * p; j <= limit; j += p) {
                    composite[j] = 1;
                }
            }
        }
    }
    return primes;
}
