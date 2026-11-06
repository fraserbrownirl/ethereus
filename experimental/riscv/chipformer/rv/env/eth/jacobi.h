#pragma once
#include <stdint.h>

// Binary Jacobi symbol on 8x32-bit limbs (little-endian d[0] = LSW).
// Variable-time: inputs are public (compressed curve points).
// Ours; written for the sol curve check.

// Jacobi(a|n) in {-1, 0, +1}. Requires n odd and n > 0, a >= 0;
// both fit in 8 limbs. Clobbers its inputs (pass copies).
int jacobi_8(uint32_t a[8], uint32_t n[8]);

// p = 2^255 - 19 in 8 limbs, for the curve check.
extern const uint32_t JACOBI_P[8];
