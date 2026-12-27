// --==:: N Language. ::==--
// Module: N -> Benchmarks -> hash -> kernel -> Rust

pub extern "C" fn kernel(mut seed: i64) -> i64 {
    let mut hash = 2_166_136_261u32;
    for _ in 0..15_000_000 {
        seed = next(seed);
        hash = (hash ^ (seed & 255) as u32).wrapping_mul(16_777_619);
    }
    hash as i64
}
