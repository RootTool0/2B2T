// --==:: N Language. ::==--
// Module: N -> Benchmarks -> sort -> kernel -> Rust

pub extern "C" fn kernel(mut seed: i64) -> i64 {
    let mut values = [0i32; 4096];
    let mut sum = 0;
    for _ in 0..160 {
        for value in &mut values {
            seed = next(seed);
            *value = seed as i32;
        }
        heap(&mut values);
        for (j, value) in values.iter().enumerate() {
            sum += *value as i64 * j as i64;
        }
    }
    sum
}

fn heap(values: &mut [i32]) {
    let size = values.len();
    for i in (0..size / 2).rev() {
        let value = values[i];
        sift(values, i, size, value);
    }
    for i in (1..size).rev() {
        let value = values[i];
        values[i] = values[0];
        sift(values, 0, i, value);
    }
}

fn sift(values: &mut [i32], mut root: usize, size: usize, value: i32) {
    while root < size / 2 {
        let mut child = root * 2 + 1;
        let mut best = values[child];
        if child + 1 < size && values[child + 1] > best {
            child += 1;
            best = values[child];
        }
        if value >= best {
            break;
        }
        values[root] = best;
        root = child;
    }
    values[root] = value;
}
