// --==:: N Language. ::==--
// Module: N -> Benchmarks -> monte_carlo -> kernel -> Rust

pub extern "C" fn kernel(mut seed: i64) -> i64 {
    let mut hits = 0;
    for _ in 0..10_000_000 {
        seed = next(seed);
        let x = seed as f64 / 2_147_483_648.0;
        seed = next(seed);
        let y = seed as f64 / 2_147_483_648.0;
        hits += (x * x + y * y <= 1.0) as i64;
    }
    hits
}
