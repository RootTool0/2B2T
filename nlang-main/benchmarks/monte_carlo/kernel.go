// --==:: N Language. ::==--
// Module: N -> Benchmarks -> monte_carlo -> kernel -> Go

package main

func kernel(seed int64) int64 {
	var hits int64
	for i := 0; i < 10000000; i++ {
		seed = next(seed)
		x := float64(seed) / 2147483648.0
		seed = next(seed)
		y := float64(seed) / 2147483648.0
		if x*x+y*y <= 1.0 {
			hits++
		}
	}
	return hits
}
