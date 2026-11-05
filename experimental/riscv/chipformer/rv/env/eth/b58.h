#pragma once
#include <stddef.h>
#include <stdint.h>

// Base58 (Bitcoin alphabet), written directly for sol (~60 lines).
// Leading 0x00 bytes <-> leading '1's, both directions.

// Encodes in[0..inlen) as NUL-terminated base58 in out. Returns 0, or -1 if
// outcap is too small (need inlen*138/100+2).
int b58_enc(char *out, size_t outcap, const uint8_t *in, size_t inlen);

// Decodes NUL-terminated base58 s into out, setting *outlen. Returns 0, -1 on
// a non-alphabet byte, -2 if outcap is too small.
int b58_dec(uint8_t *out, size_t *outlen, size_t outcap, const char *s);
