// --==:: N Language. ::==--
// Module: N -> Benchmarks -> sieve -> kernel -> Rust

pub extern "C" fn kernel(seed: i64) -> i64 {
    let mut primes = 0;
    for i in 0..120 {
        let mut composite = [0u8; 65536];
        let limit = 65000 + seed as usize + i;
        for p in 2..=limit {
            if composite[p] == 0 {
                primes += 1;
                let mut j = p * p;
                while j <= limit {
                    composite[j] = 1;
                    j += p;
                }
            }
        }
    }
    primes
}
