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

// Combined scratch (defined in eth.c): the EVM state and the NEAR, sol
// and stellar staging buffers share one union. Handlers run exclusively
// and every `run` re-inits the EVM side, so no state survives across
// commands on any side.
typedef struct {
    uint8_t io_buf[2048];
    uint8_t b58_bin[256];
    char b58_txt[356];
    union { char txt[2048]; char filetxt[2048]; } borsh_aux;
} nops_scratch_t;
// Lane buffer sizes, pinned by _Static_assert in solops.c/stellarops.c
// against the lane's own size macros.
typedef struct {
    uint8_t sha_data[2048];
    uint8_t b58_bin[1024];
    char b58_txt[1420];
    uint8_t pda_buf[566]; // 16*32+1+32+21
    // sol_line aliases borsh_bin: the dispatch line is live only during
    // the split and each handler's initial arg copy (no handler reads
    // arg/line after copying — verified), while borsh_bin is live only
    // in handle_borsh's body after its copy. Never live together.
    union { uint8_t borsh_bin[2048]; char sol_line[2048]; };
    char borsh_txt[2048];
    char borsh_filetxt[2048];
    uint8_t ix_ids[16][32];
    char memotxt[2048];
    // htmp: the shared 2048-byte arg copy of the 7 big-tmp handlers
    // (sha256/b58/pda/seed/borsh/ix/x402). One handler runs per command;
    // handlers never call each other. Distinct from sol_line because the
    // copy reads line while writing htmp.
    char htmp[2048];
} sol_scratch_t;
typedef struct {
    char line[2048];
    uint8_t raw[2600];
    uint8_t xdr_out[2048]; // XDR_CAP
    char sx_buf[2049]; // SX_CAP+1
    uint8_t sx_tmp[2049]; // SX_CAP+1
    // stkey_tmp aliases bb: handle_strkey's arg copy vs the xdr val
    // helper buffer. Different top-level handlers, one runs per command.
    union { uint8_t bb[2048]; char stkey_tmp[2048]; };
    char adsave_exec[128];
    char adsave_pre[128];
    char adsave_fn[128];
    char adsave_acb[128];
    char adsave_del[128];
    uint8_t fnsave[32];
    uint8_t xb[2048];
    char ah_adsave[128];
    uint8_t netid[32];
    uint8_t digest[32];
    uint8_t qr_mod[407]; // QR_MAXB
    uint8_t qr_func[407];
    uint8_t qr_gexp[512];
    uint8_t qr_glog[256];
    uint8_t qr_cw[346];
    uint8_t qr_fin[346];
    uint8_t qr_tmp[70];
} stellar_scratch_t;
typedef union { evm_t evm; nops_scratch_t n; sol_scratch_t sol; stellar_scratch_t stellar; } combi_scratch_t;
extern combi_scratch_t combi_scratch;

// NEAR-op entry points (defined in nops.c).
void handle_near_cmd(const char *op, const char *arg);
void handle_near_help(void);
// sol/stellar entry points (defined in solops.c/stellarops.c). Each takes
// the sub-line (eth.c strips the `sol `/`stellar ` prefix first) and
// splits op/args itself, as the lane handle_cmd did.
void handle_sol_cmd(const char *line);
void handle_stellar_cmd(const char *line);
