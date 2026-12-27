// --==:: N Language. ::==--
// Module: N -> Benchmarks -> matrix -> kernel -> Rust

pub extern "C" fn kernel(mut seed: i64) -> i64 {
    const SIZE: usize = 128;
    let mut a = [0.0; SIZE * SIZE];
    let mut b = [0.0; SIZE * SIZE];
    for j in 0..SIZE * SIZE {
        seed = next(seed);
        a[j] = (seed >> 23) as f64;
        seed = next(seed);
        b[j] = (seed >> 23) as f64;
    }

    let mut sum = 0;
    for i in 0..16 {
        for row in 0..SIZE {
            for col in 0..SIZE {
                let mut cell = 0.0;
                for k in 0..SIZE {
                    cell += a[row * SIZE + k] * b[k * SIZE + col];
                }
                sum += cell as i64;
            }
        }
        a[i] += 1.0;
    }
    sum
}
