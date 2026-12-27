// --==:: N Language. ::==--
// Module: N -> Benchmarks -> sort -> kernel -> Cpp

static void sift(int* values, std::intptr_t root, std::intptr_t size, int value) {
    while (root < size / 2) {
        std::intptr_t child = root * 2 + 1;
        int best = values[child];
        if (child + 1 < size && values[child + 1] > best) {
            ++child;
            best = values[child];
        }
        if (value >= best) {
            break;
        }
        values[root] = best;
        root = child;
    }
    values[root] = value;
}

static void heap(int* values, int size) {
    for (int i = size / 2 - 1; i >= 0; --i) {
        sift(values, i, size, values[i]);
    }
    for (int i = size - 1; i > 0; --i) {
        int value = values[i];
        values[i] = values[0];
        sift(values, 0, i, value);
    }
}

BENCHMARK long long kernel(long long seed) {
    constexpr int size = 4096;
    int values[size];
    long long sum = 0;
    for (int i = 0; i < 160; ++i) {
        for (int j = 0; j < size; ++j) {
            seed = next(seed);
            values[j] = static_cast<int>(seed);
        }
        heap(values, size);
        for (int j = 0; j < size; ++j) {
            sum += static_cast<long long>(values[j]) * j;
        }
    }
    return sum;
}
