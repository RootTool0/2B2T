// --==:: N Language. ::==--
// Module: N -> Benchmarks -> matrix -> kernel -> Cpp

BENCHMARK long long kernel(long long seed) {
    constexpr int size = 128;
    double a[size * size], b[size * size];
    for (int j = 0; j < size * size; ++j) {
        seed = next(seed);
        a[j] = seed >> 23;
        seed = next(seed);
        b[j] = seed >> 23;
    }

    long long sum = 0;
    for (int i = 0; i < 16; ++i) {
        for (int row = 0; row < size; ++row) {
            for (int col = 0; col < size; ++col) {
                double cell = 0.0;
                for (int k = 0; k < size; ++k) {
                    cell += a[row * size + k] * b[k * size + col];
                }
                sum += static_cast<long long>(cell);
            }
        }
        a[i] += 1.0;
    }
    return sum;
}
