// --==:: N Language. ::==--
// Module: N -> Benchmarks -> sort -> kernel -> Go

package main

func sift(values []int32, root, size int, value int32) {
	for root < size/2 {
		child := root*2 + 1
		best := values[child]
		if child+1 < size && values[child+1] > best {
			child++
			best = values[child]
		}
		if value >= best {
			break
		}
		values[root] = best
		root = child
	}
	values[root] = value
}

func heapSort(values []int32) {
	for i := len(values)/2 - 1; i >= 0; i-- {
		sift(values, i, len(values), values[i])
	}
	for i := len(values) - 1; i > 0; i-- {
		value := values[i]
		values[i] = values[0]
		sift(values, 0, i, value)
	}
}

func kernel(seed int64) int64 {
	var values [4096]int32
	var sum int64
	for i := 0; i < 160; i++ {
		for j := range values {
			seed = next(seed)
			values[j] = int32(seed)
		}
		heapSort(values[:])
		for j, value := range values[:] {
			sum += int64(value) * int64(j)
		}
	}
	return sum
}
