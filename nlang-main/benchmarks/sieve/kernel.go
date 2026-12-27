// --==:: N Language. ::==--
// Module: N -> Benchmarks -> sieve -> kernel -> Go

package main

func kernel(seed int64) int64 {
	var primes int64
	for i := 0; i < 120; i++ {
		var composite [65536]uint8
		limit := 65000 + int(seed) + i
		for p := 2; p <= limit; p++ {
			if composite[p] == 0 {
				primes++
				for j := p * p; j <= limit; j += p {
					composite[j] = 1
				}
			}
		}
	}
	return primes
}
