#pragma once
#include <stddef.h>
#include <stdint.h>

// Borsh schema v1 codec (buffer-to-buffer; no firmware I/O deps).
// Schema: u8..u128, i8..i128, bool, pubkey, string, vec<T>, option<T>,
// [T;N], (T,..), enum{A,B(..),..} (u8 variant index, Anchor-compatible).
// Container nesting deeper than 3 is rejected. Error returns are static
// suffix strings for "error (<suffix>)".

// vals: value tokens (enc input form). Sets *outlen. Returns NULL or error.
const char *borsh_enc(const char *schema, char **vals, int nvals,
                      uint8_t *out, size_t cap, size_t *outlen);
// Displays decoded values (dec output form) into out. Returns NULL or error.
const char *borsh_dec(const char *schema, const uint8_t *in, size_t inlen,
                      char *out, size_t cap);
// Strict UTF-8 validity (rejects overlongs, surrogates, >U+10FFFF).
// Shared with the nep366 decoder in near.c (same rule as borsh strings).
int utf8_valid(const uint8_t *s, size_t n);
