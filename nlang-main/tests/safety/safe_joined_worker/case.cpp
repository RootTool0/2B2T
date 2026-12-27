// --==:: N Language. ::==--
// Module: N -> Tests -> Safety -> safe_joined_worker -> Cpp

#include <cstdio>
#include <thread>

int main() {
    int value = 7;
    std::thread worker([&] {
        std::printf("%d", value);
    });
    worker.join();
}
