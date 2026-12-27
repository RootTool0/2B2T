// --==:: N Language. ::==--
// Module: N -> Benchmarks -> gcd -> kernel -> Cpp

BENCHMARK long long kernel(long long seed) {
    long long sum = 0;
    for (int i = 0; i < 1500000; ++i) {
        long long a = seed + i;
        long long b = 1000003;
        while (b != 0) {
            long long remainder = a % b;
            a = b;
            b = remainder;
        }
        sum += a;
    }
    return sum;
}
