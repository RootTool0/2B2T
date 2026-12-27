// --==:: N Language. ::==--
// Module: N -> Benchmarks -> hash -> kernel -> Go

package main

func kernel(seed int64) int64 {
	var sum uint32 = 2166136261
	for i := 0; i < 15000000; i++ {
		seed = next(seed)
		sum = (sum ^ uint32(seed&255)) * 16777619
	}
	return int64(sum)
}
