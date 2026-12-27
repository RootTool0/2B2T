// --==:: N Language. ::==--
// Module: N -> Benchmarks -> common -> next -> Go

package main

func next(seed int64) int64 {
	return (seed*1103515245 + 12345) & 2147483647
}
