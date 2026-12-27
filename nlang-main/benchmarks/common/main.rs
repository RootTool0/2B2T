// --==:: N Language. ::==--
// Module: N -> Benchmarks -> common -> main -> Rust

use std::io::Read;

fn main() {
    let mut input = [0u8];
    std::io::stdin().read_exact(&mut input).unwrap();
    let result = kernel(input[0] as i64);
    println!("{} {}", result >> 32, result as i32);
}
