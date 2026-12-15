package main

/*
#include <stdint.h>
*/
import "C"

//export go_add
func go_add(a C.int, b C.int) C.int { return a + b }

func main() {}
