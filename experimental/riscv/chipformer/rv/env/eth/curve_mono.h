#pragma once

// 1 if the 32-byte compressed Edwards point is on the ed25519 curve,
// else 0. Ported field code (curve_mono.c); inputs are public.
int sol_curve_is_on_curve(const unsigned char s[32]);
