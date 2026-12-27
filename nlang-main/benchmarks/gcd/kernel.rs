// --==:: N Language. ::==--
// Module: N -> Benchmarks -> gcd -> kernel -> Rust

pub extern "C" fn kernel(seed: i64) -> i64 {
    let mut sum = 0;
    for i in 0..1_500_000 {
        let (mut a, mut b) = (seed + i, 1_000_003);
        while b != 0 {
            (a, b) = (b, a % b);
        }
        sum += a;
    }
    sum
}
