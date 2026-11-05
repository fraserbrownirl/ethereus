#pragma once
// Shared helpers defined in eth.c, used by nops.c (NEAR ops). Each exists
// once in the combined image; nops.c must not redefine them.
#include <stddef.h>
#include <stdint.h>
#include "evm.h"

void put(int c);
void put_str(const char *s);
void put_hex_byte(uint8_t b);
int hex_nibble(char c);
const char *file_arg(const char *tok);
extern char file_buf[];

// Combined scratch (defined in eth.c): the EVM state and the NEAR
// staging buffers share one union. Handlers run exclusively and
// every `run` re-inits the EVM side, so no state survives across
// commands on either side.
typedef struct {
    uint8_t io_buf[2048];
    uint8_t b58_bin[256];
    char b58_txt[356];
    union { char txt[2048]; char filetxt[2048]; } borsh_aux;
} nops_scratch_t;
typedef union { evm_t evm; nops_scratch_t n; } combi_scratch_t;
extern combi_scratch_t combi_scratch;

// NEAR-op entry points (defined in nops.c).
void handle_near_cmd(const char *op, const char *arg);
void handle_near_help(void);
