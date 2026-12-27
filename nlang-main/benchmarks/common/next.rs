// --==:: N Language. ::==--
// Module: N -> Benchmarks -> common -> next -> Rust

fn next(seed: i64) -> i64 {
    (seed * 1103515245 + 12345) & 2147483647
}
