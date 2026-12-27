// --==:: N Language. ::==--
// Module: N -> Benchmarks -> gcd -> kernel -> Go

package main

func kernel(seed int64) int64 {
	var sum int64
	for i := 0; i < 1500000; i++ {
		a, b := seed+int64(i), int64(1000003)
		for b != 0 {
			a, b = b, a%b
		}
		sum += a
	}
	return sum
}
