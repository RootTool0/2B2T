// --==:: N Language. ::==--
// Module: N -> Benchmarks -> integer -> kernel -> Go

package main

func kernel(seed int64) int64 {
	var sum int64
	for i := 0; i < 30000000; i++ {
		seed = next(seed)
		sum += seed
	}
	return sum
}
