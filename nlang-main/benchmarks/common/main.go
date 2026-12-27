// --==:: N Language. ::==--
// Module: N -> Benchmarks -> common -> main -> Go

package main

import (
	"fmt"
	"os"
)

func main() {
	var input [1]byte
	if _, err := os.Stdin.Read(input[:]); err != nil {
		panic(err)
	}
	result := kernel(int64(input[0]))
	fmt.Println(result>>32, int32(result))
}
