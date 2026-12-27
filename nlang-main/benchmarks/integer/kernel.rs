// --==:: N Language. ::==--
// Module: N -> Benchmarks -> integer -> kernel -> Rust

pub extern "C" fn kernel(mut seed: i64) -> i64 {
    let mut sum = 0;
    for _ in 0..30_000_000 {
        seed = next(seed);
        sum += seed;
    }
    sum
}
