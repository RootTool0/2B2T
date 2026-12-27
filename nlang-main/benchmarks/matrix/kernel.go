// --==:: N Language. ::==--
// Module: N -> Benchmarks -> matrix -> kernel -> Go

package main

func kernel(seed int64) int64 {
	const size = 128
	var a, b [size * size]float64
	for j := range a {
		seed = next(seed)
		a[j] = float64(seed >> 23)
		seed = next(seed)
		b[j] = float64(seed >> 23)
	}
	var sum int64
	for i := 0; i < 16; i++ {
		for row := 0; row < size; row++ {
			for col := 0; col < size; col++ {
				var cell float64
				for k := 0; k < size; k++ {
					cell += a[row*size+k] * b[k*size+col]
				}
				sum += int64(cell)
			}
		}
		a[i]++
	}
	return sum
}
