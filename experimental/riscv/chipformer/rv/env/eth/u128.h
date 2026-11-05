#pragma once
#include <stdint.h>
#include <stddef.h>

// 128-bit unsigned integers, four 32-bit limbs. Narrowed copy of
// env/eth/u256.h (see env/sol/PROVENANCE.md); only what sol u64/u128 need.
typedef struct { uint32_t d[4]; } u128_t; // d0 = LSW
typedef struct { uint32_t d[8]; } u256prod_t; // full u128*u128 product

void u128_zero(u128_t *a);
void u128_one(u128_t *a);
int  u128_is_zero(const u128_t *a);
int  u128_cmp(const u128_t *a, const u128_t *b); // -1 0 1 unsigned
int  u128_fits_u64(const u128_t *a);
int  u128_add_carry(u128_t *r, const u128_t *a, const u128_t *b); // returns carry out (overflow)
int  u128_sub_borrow(u128_t *r, const u128_t *a, const u128_t *b); // returns borrow (underflow)
// NOTE: sub_borrow is NOT r==a alias-safe (borrow test reads a after the
// write); use a temp. r==b is fine; add_carry and divmod_small alias freely.
void u128_mul_full(u256prod_t *r, const u128_t *a, const u128_t *b);
int  u256prod_high_is_zero(const u256prod_t *a); // low 128 bits only?
void u128_divmod(u128_t *q, u128_t *rem, const u128_t *num, const u128_t *den); // unsigned; if den==0 q=0 rem=num
void u128_shl(u128_t *r, const u128_t *a, uint32_t shift); // shift in [0,127], >127 -> zero
int  u128_bitlen(const u128_t *a);
int  u128_parse_hex(u128_t *r, const char *s); // s hex with optional 0x, 0..32 nibbles
int  u128_dec_fits(const char *s); // a decimal literal's magnitude is at most 2**128-1
int  u128_parse_dec(u128_t *r, const char *s); // decimal, optional leading sign (negated on '-')
void u128_to_hex(const u128_t *a, char out[33]); // 32 hex chars no 0x, lowercase
void u128_to_hex_trim(const u128_t *a, char *out); // 0x + trimmed or 0x0
void u128_to_dec(const u128_t *a, char *out); // decimal unsigned
void u128_from_u64(u128_t *a, uint64_t v);
uint32_t u128_divmod_small(u128_t *q, const u128_t *a, uint32_t divisor); // returns remainder, q may be NULL
void u128_macc_small(u128_t *r, uint32_t mul, uint32_t add); // r = r*mul + add (mod 2^128)
