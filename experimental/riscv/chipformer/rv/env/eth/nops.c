// nops: NEAR ops in the combined eth-near image (branch eth-near).
// Transplanted verbatim from env/near/near.c (near-wip @4cc30ad):
// lines 113-1477 (sha256/challenge/webauthn/p256acct/b58/amount/ui/
// borsh/JSON/intents/1click handlers) plus the help text. Shared
// helpers (put/put_str/put_hex_byte/hex_nibble/file_arg/file_buf)
// come from eth.c via "nops.h" and exist once; keccak likewise.
// near.c mains/dispatch/buffers stay behind (eth layout wins).
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <ctype.h>
#include <stdlib.h>
#include "rt.h"
#include "util.h"
#include "u128.h"
#include "b58.h"
#include "conte/sha256.h"
#include "keccak.h"
#include "borsh.h"
#include "nops.h"

// ---- sha256 ----
// Shared 2K staging buffer: sha256 input, borsh in/out, and the intents
// input take turns in it (handlers run exclusively; RAM is 32K with the
// stack, so separate buffers overflow the bridge's stack).
#define IO_BUF 2048
#define io_buf (combi_scratch.n.io_buf)
#define sha_data io_buf
// Shared sha256-over-arg core: the whole trimmed arg is the input (0x
// hex, 'quoted'/\"quoted\" strip, or bare literal incl. spaces); @file
// resolves first. challenge (WebAuthn, SDK makeChallenge) hashes
// payload bytes exactly this way, so both handlers call it.
static void sha256_arg(const char *arg){
    char tmp[2048]; cpy_cap(tmp, arg, sizeof(tmp));
    char *s=tmp;
    while(isspace((unsigned char)*s)) s++;
    char *e=s+strlen(s); while(e>s && isspace((unsigned char)e[-1])){ e--; *e=0; }
    if(!*s){ put_str("error (no input)\n"); return; }
    if(s[0]=='@'){ const char *f=file_arg(s); if(!f){ put_str("error (no file)\n"); return; } s=(char*)f; }
    size_t dlen=0;
    if(s[0]=='0' && (s[1]=='x'||s[1]=='X')){
        const char *h=s+2;
        size_t hl=strlen(h);
        if(hl%2!=0){ put_str("error (bad hex)\n"); return; }
        if(hl/2>sizeof(sha_data)){ put_str("error (too long)\n"); return; }
        for(size_t i=0;i<hl/2;i++){
            int hi=hex_nibble(h[i*2]), lo=hex_nibble(h[i*2+1]);
            if(hi<0||lo<0){ put_str("error (bad hex)\n"); return; }
            sha_data[dlen++]=(hi<<4)|lo;
        }
    } else if( strlen(s)>=2 && ((s[0]=='\'' && s[strlen(s)-1]=='\'') || (s[0]=='"' && s[strlen(s)-1]=='"')) ){
        size_t l=strlen(s);
        if(l-2>sizeof(sha_data)){ put_str("error (too long)\n"); return; }
        memcpy(sha_data, s+1, l-2); dlen=l-2;
    } else {
        dlen=strlen(s);
        if(dlen>sizeof(sha_data)){ put_str("error (too long)\n"); return; }
        memcpy(sha_data,s,dlen);
    }
    if(dlen>1100){ put_str("error (too long)\n"); return; }
    SHA256_CTX ctx; sha256_init(&ctx); sha256_update(&ctx, sha_data, dlen);
    uint8_t out[32]; sha256_final(&ctx, out);
    put_str("0x");
    for(int i=0;i<32;i++) put_hex_byte(out[i]);
    put('\n');
}
static void handle_sha256(const char *arg){ sha256_arg(arg); }
// WebAuthn challenge (defuse SDK makeChallenge): sha256 over the exact
// payload bytes, same input rules as sha256.
static void handle_challenge(const char *arg){ sha256_arg(arg); }
// One webauthn token into dst: @file resolves (0x hex content), 0x
// hex decodes, anything else is bare literal bytes. 0 ok, -1 no
// file, -2 bad hex, -3 too long.
static int watok(const char *tok, uint8_t *dst, size_t *n){
    const char *s=tok;
    if(s[0]=='@'){ s=file_arg(s); if(!s) return -1; }
    if(s[0]=='0'&&(s[1]=='x'||s[1]=='X')){
        const char *h=s+2; size_t hl=strlen(h);
        if(hl%2!=0) return -2;
        if(hl/2>IO_BUF) return -3;
        for(size_t i=0;i<hl/2;i++){
            int hi=hex_nibble(h[i*2]), lo=hex_nibble(h[i*2+1]);
            if(hi<0||lo<0) return -2;
            dst[i]=(hi<<4)|lo;
        }
        *n=hl/2; return 0;
    }
    *n=strlen(s);
    if(*n>IO_BUF) return -3;
    memcpy(dst,s,*n); return 0;
}
// WebAuthn signed bytes (SDK verifyWebAuthnSignature): authenticatorData
// || sha256(clientDataJSON). Two whitespace-free tokens; compact JSON
// (no spaces) rides inline as the second token, spaced JSON via 0x/@file.
static void handle_webauthn(const char *arg){
    char tmp[2048]; cpy_cap(tmp, arg, sizeof(tmp));
    char *toks[2]; int ntok=0;
    char *p=tmp;
    for(;;){
        while(isspace((unsigned char)*p)) p++;
        if(!*p) break;
        if(ntok>=2){ put_str("error (bad op)\n"); return; }
        toks[ntok++]=p;
        while(*p && !isspace((unsigned char)*p)) p++;
        if(*p) *p++=0;
    }
    if(ntok==0){ put_str("error (no input)\n"); return; }
    if(ntok!=2){ put_str("error (bad op)\n"); return; }
    size_t an, cn; int rc;
    // Token 0 first (field order), then the client hash; io_buf holds
    // one token at a time, so token 0 is decoded again for streaming
    // (already validated — the second decode cannot fail).
    if((rc=watok(toks[0],io_buf,&an))) goto werr;
    if((rc=watok(toks[1],io_buf,&cn))) goto werr;
    uint8_t chash[32];
    { SHA256_CTX ctx; sha256_init(&ctx); sha256_update(&ctx, io_buf, cn);
      sha256_final(&ctx, chash); }
    watok(toks[0],io_buf,&an);
    put_str("0x");
    for(size_t i=0;i<an;i++) put_hex_byte(io_buf[i]);
    for(int i=0;i<32;i++) put_hex_byte(chash[i]);
    put('\n');
    return;
werr:
    put_str(rc==-1?"error (no file)\n":rc==-2?"error (bad hex)\n":"error (too long)\n");
}
// P-256 Intents account (defuse SDK authIdentity): keccak256("p256"
// || 64-byte uncompressed key), last 20 bytes, 0x-prefixed. One
// token: 0x hex, @file (0x hex content), or bare 64 literal bytes.
static void handle_p256acct(const char *arg){
    char tmp[2048]; cpy_cap(tmp, arg, sizeof(tmp));
    char *p=tmp;
    while(isspace((unsigned char)*p)) p++;
    char *e=p+strlen(p); while(e>p && isspace((unsigned char)e[-1])){ e--; *e=0; }
    if(!*p){ put_str("error (no input)\n"); return; }
    for(char *q=p;*q;q++) if(isspace((unsigned char)*q)){ put_str("error (bad op)\n"); return; }
    size_t n; int rc=watok(p,io_buf,&n);
    if(rc==-1){ put_str("error (no file)\n"); return; }
    if(rc==-2){ put_str("error (bad hex)\n"); return; }
    if(rc==-3){ put_str("error (too long)\n"); return; }
    if(n!=64){ put_str("error (bad key)\n"); return; }
    uint8_t pre[4+64]; pre[0]='p'; pre[1]='2'; pre[2]='5'; pre[3]='6';
    memcpy(pre+4,io_buf,64);
    uint8_t h[32]; keccak256(pre,sizeof(pre),h);
    put_str("0x");
    for(int i=12;i<32;i++) put_hex_byte(h[i]);
    put('\n');
}

// ---- b58 ----
// Binary cap: 256 bytes (4x a signature; pubkeys/hashes are 32). The
// conversion is quadratic, so 1024 bytes would cost ~15M trace tokens
// against ~60k command budgets. Longer inputs are error (too long).
#define B58_MAX_BIN 256
#define b58_bin (combi_scratch.n.b58_bin)
#define b58_txt (combi_scratch.n.b58_txt)
static void handle_b58(const char *arg){
    char tmp[2048]; cpy_cap(tmp, arg, sizeof(tmp));
    char *s=tmp;
    while(isspace((unsigned char)*s)) s++;
    char *sp=s;
    while(*sp && !isspace((unsigned char)*sp)) sp++;
    char sub[8]; size_t sl=sp-s; if(sl>=sizeof(sub)) sl=sizeof(sub)-1;
    memcpy(sub,s,sl); sub[sl]=0;
    char *pay=sp; while(isspace((unsigned char)*pay)) pay++;
    char *pe=pay+strlen(pay); while(pe>pay && isspace((unsigned char)pe[-1])){ pe--; *pe=0; }
    if(strcmp(sub,"enc")==0){
        if(!*pay){ put_str("error (no input)\n"); return; }
        if(pay[0]=='@'){ const char *f=file_arg(pay); if(!f){ put_str("error (no file)\n"); return; } pay=(char*)f; }
        const char *h=pay;
        if(h[0]=='0'&&(h[1]=='x'||h[1]=='X')) h+=2;
        size_t hl=strlen(h);
        if(hl%2!=0){ put_str("error (bad hex)\n"); return; }
        if(hl/2>B58_MAX_BIN){ put_str("error (too long)\n"); return; }
        for(size_t i=0;i<hl/2;i++){
            int hi=hex_nibble(h[i*2]), lo=hex_nibble(h[i*2+1]);
            if(hi<0||lo<0){ put_str("error (bad hex)\n"); return; }
            b58_bin[i]=(hi<<4)|lo;
        }
        if(b58_enc(b58_txt,sizeof(b58_txt),b58_bin,hl/2)!=0){ put_str("error (too long)\n"); return; }
        put_str(b58_txt); put('\n');
    } else if(strcmp(sub,"dec")==0){
        if(!*pay){ put_str("error (no input)\n"); return; }
        if(pay[0]=='@'){ const char *f=file_arg(pay); if(!f){ put_str("error (no file)\n"); return; } pay=(char*)f; }
        size_t blen=0;
        int rc=b58_dec(b58_bin,&blen,B58_MAX_BIN,pay);
        if(rc==-1){ put_str("error (bad base58)\n"); return; }
        if(rc==-2){ put_str("error (too long)\n"); return; }
        put_str("0x");
        for(size_t i=0;i<blen;i++) put_hex_byte(b58_bin[i]);
        put('\n');
    } else {
        put_str("error (unknown cmd)\n");
    }
}

// ---- amount / ui (u128) ----
// NEAR-flavored decimal conversion. YoctoNEAR needs u128 (u64 caps at
// ~18 NEAR) and up to 38 decimals (10^38 < 2^128-1 < 10^39), so this is
// new u128 code in sol's shape/error taxonomy, not a copy of the u64
// handlers: (no input), (bad dec), (underflow) on '-', (precision)
// when fraction digits exceed the scale, (overflow) past u128, (range)
// on decimals outside 0..38.

// result = a*b + c with overflow signal. Returns 0, or -1 on overflow.
static int u128_mul_add(u128_t *r, const u128_t *a, const u128_t *b, const u128_t *c){
    u256prod_t p; u128_mul_full(&p, a, b);
    if(!u256prod_high_is_zero(&p)) return -1;
    u128_t lo; lo.d[0]=p.d[0]; lo.d[1]=p.d[1]; lo.d[2]=p.d[2]; lo.d[3]=p.d[3];
    if(u128_add_carry(r, &lo, c)) return -1;
    return 0;
}

static void u128_pow10(u128_t *r, int e){
    u128_one(r);
    for(int i=0;i<e;i++) u128_macc_small(r, 10, 0);
}

// Splits "<token1> <token2>" with exactly two tokens. Returns 0 with *t1/*t2
// set, -1 if the second token is missing, -2 on trailing garbage.
static int split_two(char *s, char **t1, char **t2){
    while(isspace((unsigned char)*s)) s++;
    if(!*s) return -1;
    *t1=s;
    while(*s && !isspace((unsigned char)*s)) s++;
    if(!*s) return -1;
    *s++=0;
    while(isspace((unsigned char)*s)) s++;
    if(!*s) return -1;
    *t2=s;
    while(*s && !isspace((unsigned char)*s)) s++;
    while(isspace((unsigned char)*s)) s++;
    if(*s) return -2;
    // NUL-terminate t2 (back up over the token end)
    char *e=*t2; while(*e && !isspace((unsigned char)*e)) e++; *e=0;
    return 0;
}

static int parse_decimals(const char *s, int *out){
    while(isspace((unsigned char)*s)) s++;
    if(!isdigit((unsigned char)*s)) return -1;
    long v=0;
    while(isdigit((unsigned char)*s)){ v=v*10+(*s++-'0'); if(v>100) return -2; }
    while(isspace((unsigned char)*s)) s++;
    if(*s) return -1;
    if(v<0||v>38) return -2;
    *out=(int)v;
    return 0;
}

// ui-decimal string -> integer raw = value * 10^scale (u128). Same return
// codes as sol's scale_decimal: -1 bad shape, -2 '-', -3 precision, -4
// overflow. Same validation order as the oracle.
static int scale_dec_128(const char *s, int scale, u128_t *out){
    while(isspace((unsigned char)*s)) s++;
    int neg=0;
    if(*s=='-'){ neg=1; s++; } else if(*s=='+') s++;
    if(!isdigit((unsigned char)*s)) return -1;
    const char *p=s;
    while(isdigit((unsigned char)*p)) p++;
    const char *fp_start=NULL; int nfrac=0;
    if(*p=='.'){
        p++;
        if(!isdigit((unsigned char)*p)) return -1;
        fp_start=p;
        while(isdigit((unsigned char)*p)){ p++; nfrac++; }
    }
    while(isspace((unsigned char)*p)) p++;
    if(*p) return -1;
    if(neg) return -2;
    if(nfrac>scale) return -3;
    u128_t sc; u128_pow10(&sc, scale);
    u128_t fp; u128_zero(&fp);
    for(const char *q=fp_start;q&&q<fp_start+nfrac;q++) u128_macc_small(&fp, 10, (uint32_t)(*q-'0'));
    u128_t m; u128_pow10(&m, scale-nfrac);
    u128_t fps; u256prod_t t; u128_mul_full(&t, &fp, &m);
    // fp < 10^nfrac so fp*10^(scale-nfrac) < 10^scale <= 10^38: fits.
    fps.d[0]=t.d[0]; fps.d[1]=t.d[1]; fps.d[2]=t.d[2]; fps.d[3]=t.d[3];
    u128_t ip; u128_zero(&ip);
    const char *q=s; u128_t ten, dgt;
    u128_from_u64(&ten, 10);
    while(isdigit((unsigned char)*q)){
        u128_from_u64(&dgt, (uint64_t)(*q++-'0'));
        if(u128_mul_add(&ip, &ip, &ten, &dgt)) return -4;
    }
    if(u128_mul_add(out, &ip, &sc, &fps)) return -4;
    return 0;
}

static void put_u128_dec(const u128_t *a){
    char buf[40]; u128_to_dec(a, buf); put_str(buf);
}

static void handle_amount(const char *arg){
    char tmp[512]; cpy_cap(tmp, arg, sizeof(tmp));
    char *t1,*t2;
    int sr=split_two(tmp,&t1,&t2);
    if(sr==-1){ put_str("error (no input)\n"); return; }
    if(sr==-2){ put_str("error (bad dec)\n"); return; }
    int dec=0, pr=parse_decimals(t2,&dec);
    if(pr==-1){ put_str("error (bad dec)\n"); return; }
    if(pr==-2){ put_str("error (range)\n"); return; }
    u128_t v;
    int rc=scale_dec_128(t1,dec,&v);
    if(rc==-1){ put_str("error (bad dec)\n"); return; }
    if(rc==-2){ put_str("error (underflow)\n"); return; }
    if(rc==-3){ put_str("error (precision)\n"); return; }
    if(rc==-4){ put_str("error (overflow)\n"); return; }
    put_u128_dec(&v); put('\n');
}

// Strict u128 literal: decimal digits or 0x-hex, no sign, nothing else.
static int parse_u128_strict(const char *s, u128_t *out){
    while(isspace((unsigned char)*s)) s++;
    if(*s=='-'||*s=='+') return -1;
    int hex=0;
    if(s[0]=='0'&&(s[1]=='x'||s[1]=='X')){ hex=1; s+=2; }
    if(!*s) return -1;
    if(hex){
        if(!isxdigit((unsigned char)*s)) return -1;
        const char *p=s; int n=0;
        while(isxdigit((unsigned char)*p)){ p++; n++; }
        while(isspace((unsigned char)*p)) p++;
        if(*p || n>32) return -1;
        return u128_parse_hex(out, s);
    }
    if(!isdigit((unsigned char)*s)) return -1;
    const char *p=s;
    while(isdigit((unsigned char)*p)) p++;
    const char *e=p;
    while(isspace((unsigned char)*p)) p++;
    if(*p) return -1;
    char num[128]; size_t n=e-s;
    if(n>=sizeof(num)) return -1;
    memcpy(num, s, n); num[n]=0;
    if(!u128_dec_fits(num)) return -1;
    return u128_parse_dec(out, num);
}

// Prints raw/scale with `decimals` fractional digits, trailing zeros
// trimmed ("0" for zero, no decimal point when the fraction is zero).
static void put_scaled_128(const u128_t *raw, int decimals){
    u128_t sc; u128_pow10(&sc, decimals);
    u128_t q, rem; u128_divmod(&q, &rem, raw, &sc);
    put_u128_dec(&q);
    if(decimals>0 && !u128_is_zero(&rem)){
        char fbuf[40]; u128_to_dec(&rem, fbuf);
        int len=strlen(fbuf);
        put('.');
        for(int i=len;i<decimals;i++) put('0');
        int fl=len;
        while(fl>0 && fbuf[fl-1]=='0') fl--;
        for(int i=0;i<fl;i++) put(fbuf[i]);
    }
    put('\n');
}

static void handle_ui(const char *arg){
    char tmp[512]; cpy_cap(tmp, arg, sizeof(tmp));
    char *t1,*t2;
    int sr=split_two(tmp,&t1,&t2);
    if(sr==-1){ put_str("error (no input)\n"); return; }
    if(sr==-2){ put_str("error (bad dec)\n"); return; }
    u128_t v;
    if(parse_u128_strict(t1,&v)!=0){ put_str("error (bad dec)\n"); return; }
    int dec=0, pr=parse_decimals(t2,&dec);
    if(pr==-1){ put_str("error (bad dec)\n"); return; }
    if(pr==-2){ put_str("error (range)\n"); return; }
    put_scaled_128(&v,dec);
}

// ---- borsh ----
#define BORSH_MAX_TOKS 128
#define BORSH_BUF IO_BUF
#define borsh_bin io_buf
// One buffer, two exclusive uses (eth-near RAM): dec output text and
// enc @file staging never live together (different subcommands).
#define borsh_txt (combi_scratch.n.borsh_aux.txt)
#define borsh_filetxt (combi_scratch.n.borsh_aux.filetxt)
static void handle_borsh(const char *arg){
    char tmp[2048]; cpy_cap(tmp, arg, sizeof(tmp));
    char *toks[2+BORSH_MAX_TOKS]; int ntok=0;
    char *p=tmp;
    for(;;){
        while(isspace((unsigned char)*p)) p++;
        if(!*p) break;
        if(ntok>=2+BORSH_MAX_TOKS){ put_str("error (too many)\n"); return; }
        toks[ntok++]=p;
        while(*p && !isspace((unsigned char)*p)) p++;
        if(*p) *p++=0;
    }
    if(ntok<2){ put_str(ntok==0?"error (no input)\n":"error (bad op)\n"); return; }
    int is_enc=strcmp(toks[0],"enc")==0, is_dec=strcmp(toks[0],"dec")==0;
    if(!is_enc&&!is_dec){ put_str("error (bad op)\n"); return; }
    if(is_enc){
        // @file values: hex-decoded text substitutes the token (NUL-free).
        size_t foff=0;
        for(int i=2;i<ntok;i++){
            if(toks[i][0]!='@') continue;
            const char *f=file_arg(toks[i]);
            if(!f){ put_str("error (no file)\n"); return; }
            size_t hl=strlen(f);
            if(hl%2!=0){ put_str("error (bad hex)\n"); return; }
            if(foff+hl/2+1>sizeof(borsh_filetxt)){ put_str("error (too big)\n"); return; }
            for(size_t k=0;k<hl/2;k++){
                int hi=hex_nibble(f[k*2]), lo=hex_nibble(f[k*2+1]);
                if(hi<0||lo<0){ put_str("error (bad hex)\n"); return; }
                uint8_t b=(hi<<4)|lo;
                if(b==0){ put_str("error (bad value)\n"); return; }
                borsh_filetxt[foff+k]=(char)b;
            }
            borsh_filetxt[foff+hl/2]=0;
            toks[i]=borsh_filetxt+foff;
            foff+=hl/2+1;
        }
        size_t outlen=0;
        const char *er=borsh_enc(toks[1],toks+2,ntok-2,borsh_bin,sizeof(borsh_bin),&outlen);
        if(er){ put_str("error ("); put_str(er); put_str(")\n"); return; }
        put_str("0x");
        for(size_t i=0;i<outlen;i++) put_hex_byte(borsh_bin[i]);
        put('\n');
        return;
    }
    if(ntok!=3){ put_str("error (bad op)\n"); return; }
    const char *h=toks[2];
    if(h[0]=='@'){ h=file_arg(h); if(!h){ put_str("error (no file)\n"); return; } }
    if(h[0]=='0'&&(h[1]=='x'||h[1]=='X')) h+=2;
    size_t hl=strlen(h);
    if(hl%2!=0){ put_str("error (bad hex)\n"); return; }
    if(hl/2>sizeof(borsh_bin)){ put_str("error (too big)\n"); return; }
    for(size_t i=0;i<hl/2;i++){
        int hi=hex_nibble(h[i*2]), lo=hex_nibble(h[i*2+1]);
        if(hi<0||lo<0){ put_str("error (bad hex)\n"); return; }
        borsh_bin[i]=(hi<<4)|lo;
    }
    const char *er=borsh_dec(toks[1],borsh_bin,hl/2,borsh_txt,sizeof(borsh_txt));
    if(er){ put_str("error ("); put_str(er); put_str(")\n"); return; }
    put_str(borsh_txt); put('\n');
}

// nep413 (NEP-413 message hashing) removed by the re-scope: the agent signs
// with a WebAuthn P-256 key, not a NEAR account. See git history.

// nep366 (NEP-366 SignedDelegateAction decode) removed by the re-scope:
// the agent signs with a WebAuthn P-256 key. n366out + the n366_put*
// helpers stay: the intents JSON printer below reuses them.
typedef struct { int pass; } n366out; // pass 0: validate; pass 1: stream

enum { N366_OK=0, N366_BAD=-1, N366_UTF8=-2, N366_KEY=-3, N366_SIG=-4,
       N366_UNSUP=-5, N366_BIG=-6 };

static int n366_puts(n366out *o, const char *s){
    if(o->pass) put_str(s); return N366_OK;
}
static int n366_putmem(n366out *o, const uint8_t *b, size_t n){
    if(o->pass) for(size_t i=0;i<n;i++) put(b[i]);
    return N366_OK;
}
static int n366_puthex(n366out *o, const uint8_t *b, size_t n){
    if(o->pass) for(size_t i=0;i<n;i++) put_hex_byte(b[i]);
    return N366_OK;
}
static int n366_put128(n366out *o, const u128_t *v){
    char t[40]; u128_to_dec(v,t); return n366_puts(o,t);
}
static int n366_put64(n366out *o, uint64_t v){
    u128_t t; u128_from_u64(&t,v); return n366_put128(o,&t);
}
// (nep366 key/signature/permission/action printers removed here.)
// ---- JSON core (intents) ----
// Minimal strict JSON walker: validation-skipping, streaming string
// reads (no buffers; RAM is full), dotted key matching. Matches
// serde_json on: escapes incl \uXXXX/surrogates (lone rejected),
// raw controls rejected, number grammar, literals, unknown fields
// skipped. Duplicate keys: first wins for display, all validated
// (serde takes last; pathological, documented here). Nesting past 32
// is bad json (C stack). Whole-input UTF-8 is checked by callers.
typedef struct { const uint8_t *d; size_t n; size_t p; } js_t;
// Spans from jobj_spans/jmap_step are relative to the walked cursor's
// base; callers crossing a level convert to absolute (+= parent start).
typedef struct { size_t start, end; } jspan_t;
enum { JI_OK=0, JI_JSON=-1, JI_INTENTS=-2, JI_TOKEN=-3, JI_NONCE=-4, JI_UNSUP=-5 };
#define JSTR_END -1
#define JSTR_BAD -2
#define JKEY_UNKNOWN -6 // distinct from JI_* and JSTR_* (see jkey_match)
static void jws(js_t *js){
    while(js->p<js->n){ uint8_t c=js->d[js->p];
        if(c==' '||c=='\t'||c=='\n'||c=='\r') js->p++; else break; }
}
static int jlit(js_t *js, const char *s){
    size_t l=strlen(s);
    if(js->p+l>js->n || memcmp(js->d+js->p,s,l)) return JI_JSON;
    js->p+=l; return JI_OK;
}
static int jnum(js_t *js){
    size_t p=js->p, n=js->n; const uint8_t *d=js->d;
    if(p<n && d[p]=='-') p++;
    if(p>=n) return JI_JSON;
    if(d[p]=='0') p++;
    else if(d[p]>='1' && d[p]<='9'){ while(p<n && d[p]>='0' && d[p]<='9') p++; }
    else return JI_JSON;
    if(p<n && d[p]=='.'){ p++; if(p>=n || d[p]<'0' || d[p]>'9') return JI_JSON;
        while(p<n && d[p]>='0' && d[p]<='9') p++; }
    if(p<n && (d[p]=='e'||d[p]=='E')){ p++; if(p<n && (d[p]=='+'||d[p]=='-')) p++;
        if(p>=n || d[p]<'0' || d[p]>'9') return JI_JSON;
        while(p<n && d[p]>='0' && d[p]<='9') p++; }
    js->p=p; return JI_OK;
}
// Streaming unescaped-string reader over js (caller: jstr_begin once).
typedef struct { js_t *js; uint32_t pend; int npend; int done; } jstrrd;
static int jstr_begin(js_t *js, jstrrd *r){
    if(js->p>=js->n || js->d[js->p]!='"') return JI_JSON;
    js->p++; r->js=js; r->pend=0; r->npend=0; r->done=0; return JI_OK;
}
// Next unescaped byte, JSTR_END (closing quote consumed), or JSTR_BAD.
static int jstr_next(jstrrd *r){
    js_t *js=r->js;
    if(r->done) return JSTR_END;
    if(r->npend){ int b=(r->pend>>((r->npend-1)*8))&0xFF; r->npend--; return b; }
    if(js->p>=js->n) return JSTR_BAD;
    uint8_t c=js->d[js->p++];
    if(c=='"'){ r->done=1; return JSTR_END; }
    if(c=='\\'){
        if(js->p>=js->n) return JSTR_BAD;
        uint8_t e=js->d[js->p++];
        if(e=='"') return '"'; if(e=='\\') return '\\'; if(e=='/') return '/';
        if(e=='b') return '\b'; if(e=='f') return '\f';
        if(e=='n') return '\n'; if(e=='r') return '\r'; if(e=='t') return '\t';
        if(e!='u') return JSTR_BAD;
        if(js->p+4>js->n) return JSTR_BAD;
        uint32_t cp=0;
        for(int i=0;i<4;i++){ int v=hex_nibble(js->d[js->p+i]);
            if(v<0) return JSTR_BAD; cp=(cp<<4)|(uint32_t)v; }
        js->p+=4;
        if(cp>=0xD800 && cp<=0xDBFF){
            if(js->p+6>js->n || js->d[js->p]!='\\' || js->d[js->p+1]!='u') return JSTR_BAD;
            uint32_t lo=0;
            for(int i=0;i<4;i++){ int v=hex_nibble(js->d[js->p+2+i]);
                if(v<0) return JSTR_BAD; lo=(lo<<4)|(uint32_t)v; }
            if(lo<0xDC00 || lo>0xDFFF) return JSTR_BAD;
            js->p+=6;
            cp=0x10000u+((cp-0xD800u)<<10)+(lo-0xDC00u);
        } else if(cp>=0xDC00 && cp<=0xDFFF) return JSTR_BAD;
        uint8_t tmp[4]; int m;
        if(cp<0x80){ tmp[0]=(uint8_t)cp; m=1; }
        else if(cp<0x800){ tmp[0]=(uint8_t)(0xC0|(cp>>6)); tmp[1]=(uint8_t)(0x80|(cp&0x3F)); m=2; }
        else if(cp<0x10000){ tmp[0]=(uint8_t)(0xE0|(cp>>12)); tmp[1]=(uint8_t)(0x80|((cp>>6)&0x3F));
            tmp[2]=(uint8_t)(0x80|(cp&0x3F)); m=3; }
        else { tmp[0]=(uint8_t)(0xF0|(cp>>18)); tmp[1]=(uint8_t)(0x80|((cp>>12)&0x3F));
            tmp[2]=(uint8_t)(0x80|((cp>>6)&0x3F)); tmp[3]=(uint8_t)(0x80|(cp&0x3F)); m=4; }
        for(int i=1;i<m;i++) r->pend=(r->pend<<8)|tmp[i];
        r->npend=m-1;
        return tmp[0];
    }
    if(c<0x20) return JSTR_BAD;
    return c;
}
// Validate + skip any JSON value (depth-capped recursion).
static int jval_skip(js_t *js, int depth){
    if(depth>32) return JI_JSON;
    jws(js);
    if(js->p>=js->n) return JI_JSON;
    uint8_t c=js->d[js->p];
    if(c=='"'){ jstrrd r; if(jstr_begin(js,&r)) return JI_JSON;
        int b; do{ b=jstr_next(&r); }while(b>=0);
        return b==JSTR_END?JI_OK:JI_JSON; }
    if(c=='{'){ js->p++; jws(js);
        if(js->p<js->n && js->d[js->p]=='}'){ js->p++; return JI_OK; }
        for(;;){ jstrrd r; if(jstr_begin(js,&r)) return JI_JSON;
            int b; do{ b=jstr_next(&r); }while(b>=0);
            if(b!=JSTR_END) return JI_JSON;
            jws(js);
            if(js->p>=js->n || js->d[js->p]!=':') return JI_JSON;
            js->p++;
            if(jval_skip(js,depth+1)) return JI_JSON;
            jws(js);
            if(js->p>=js->n) return JI_JSON;
            if(js->d[js->p]==','){ js->p++; jws(js); continue; }
            if(js->d[js->p]=='}'){ js->p++; return JI_OK; }
            return JI_JSON; } }
    if(c=='['){ js->p++; jws(js);
        if(js->p<js->n && js->d[js->p]==']'){ js->p++; return JI_OK; }
        for(;;){ if(jval_skip(js,depth+1)) return JI_JSON;
            jws(js);
            if(js->p>=js->n) return JI_JSON;
            if(js->d[js->p]==','){ js->p++; jws(js); continue; }
            if(js->d[js->p]==']'){ js->p++; return JI_OK; }
            return JI_JSON; } }
    if(c=='t') return jlit(js,"true");
    if(c=='f') return jlit(js,"false");
    if(c=='n') return jlit(js,"null");
    if(c=='-' || (c>='0' && c<='9')) return jnum(js);
    return JI_JSON;
}
// Consumes a string, matching unescaped content against names (exact).
// Returns the index, JKEY_UNKNOWN, or JI_JSON on malformed JSON.
static int jkey_match(js_t *js, const char *const *names, int n){
    jstrrd r; if(jstr_begin(js,&r)) return JI_JSON;
    uint32_t alive=(n>=32)?0xFFFFFFFFu:((n==0)?0u:((1u<<n)-1u));
    size_t pos=0;
    for(;;){
        int b=jstr_next(&r);
        if(b==JSTR_BAD) return JI_JSON;
        if(b==JSTR_END) break;
        for(int i=0;i<n;i++) if(alive&(1u<<i)){
            if(names[i][pos]==0 || (uint8_t)names[i][pos]!=(uint8_t)b) alive&=~(1u<<i);
        }
        pos++;
    }
    for(int i=0;i<n;i++) if(alive&(1u<<i)){
        if(names[i][pos]==0) return i;
    }
    return JKEY_UNKNOWN;
}
// Walks the object at js (expects '{'), recording value spans for the
// wanted keys (first occurrence) into spans[] (n entries, .end=0 when
// absent). Unknown/dup keys are validation-skipped. Returns JI_OK or
// JI_JSON. *seen gets the found bitmask.
static int jobj_spans(js_t *js, const char *const *names, int n,
                      jspan_t *spans, uint32_t *seen){
    uint32_t mask=0;
    for(int i=0;i<n;i++){ spans[i].start=0; spans[i].end=0; }
    jws(js);
    if(js->p>=js->n || js->d[js->p]!='{') return JI_JSON;
    js->p++; jws(js);
    if(js->p<js->n && js->d[js->p]=='}'){ js->p++; *seen=0; return JI_OK; }
    for(;;){
        int k=jkey_match(js,names,n);
        if(k==JI_JSON) return JI_JSON;
        jws(js);
        if(js->p>=js->n || js->d[js->p]!=':') return JI_JSON;
        js->p++;
        size_t vs=js->p;
        if(jval_skip(js,1)) return JI_JSON;
        if(k>=0 && !(mask&(1u<<k))){ spans[k].start=vs; spans[k].end=js->p; mask|=(1u<<k); }
        jws(js);
        if(js->p>=js->n) return JI_JSON;
        if(js->d[js->p]==','){ js->p++; jws(js); continue; }
        if(js->d[js->p]=='}'){ js->p++; *seen=mask; return JI_OK; }
        return JI_JSON;
    }
}
// The string at span, unescaped, streamed to o (pass-gated). Span
// readers run on validated spans, so any failure is a schema failure
// (JI_INTENTS); JSON-syntax failures are unreachable here.
static int jspan_print(const uint8_t *base, jspan_t sp, n366out *o){
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    jws(&sub);
    jstrrd r;
    if(jstr_begin(&sub,&r)) return JI_INTENTS;
    for(;;){ int b=jstr_next(&r);
        if(b==JSTR_BAD) return JI_INTENTS;
        if(b==JSTR_END) break;
        if(o->pass) put(b); }
    jws(&sub);
    return sub.p==sub.n?JI_OK:JI_INTENTS;
}
// Strict Rust-FromStr u128 over a string span (optional +, digits).
static int jspan_u128(const uint8_t *base, jspan_t sp, u128_t *v){
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    jws(&sub);
    jstrrd r; int b;
    if(jstr_begin(&sub,&r)) return JI_INTENTS;
    b=jstr_next(&r);
    if(b=='+') b=jstr_next(&r);
    if(b==JSTR_END || b==JSTR_BAD) return JI_INTENTS;
    u128_t ten; u128_from_u64(&ten,10);
    u128_zero(v);
    int nd=0;
    for(;;){
        if(b==JSTR_END) break;
        if(b==JSTR_BAD || b<'0' || b>'9') return JI_INTENTS;
        u128_t dgt; u128_from_u64(&dgt,(uint64_t)(b-'0'));
        u256prod_t p; u128_mul_full(&p,v,&ten);
        if(!u256prod_high_is_zero(&p)) return JI_INTENTS;
        u128_t lo; lo.d[0]=p.d[0]; lo.d[1]=p.d[1]; lo.d[2]=p.d[2]; lo.d[3]=p.d[3];
        if(u128_add_carry(v,&lo,&dgt)) return JI_INTENTS;
        nd++;
        b=jstr_next(&r);
    }
    if(!nd) return JI_INTENTS;
    jws(&sub);
    return sub.p==sub.n?JI_OK:JI_INTENTS;
}
// Strict i128 over a string span: optional +/-, digits,
// -(2^127)..2^127-1. Magnitude to *mag, sign to *neg (0/1; "-0" → 0).
static int jspan_i128(const uint8_t *base, jspan_t sp, u128_t *mag, int *neg){
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    jws(&sub);
    jstrrd r; int b;
    if(jstr_begin(&sub,&r)) return JI_INTENTS;
    b=jstr_next(&r);
    int ng=0;
    if(b=='+') b=jstr_next(&r);
    else if(b=='-'){ ng=1; b=jstr_next(&r); }
    if(b==JSTR_END || b==JSTR_BAD) return JI_INTENTS;
    u128_t v, ten; u128_from_u64(&ten,10); u128_zero(&v);
    int nd=0;
    for(;;){
        if(b==JSTR_END) break;
        if(b==JSTR_BAD || b<'0' || b>'9') return JI_INTENTS;
        u128_t dgt; u128_from_u64(&dgt,(uint64_t)(b-'0'));
        u256prod_t p; u128_mul_full(&p,&v,&ten);
        if(!u256prod_high_is_zero(&p)) return JI_INTENTS;
        u128_t lo; lo.d[0]=p.d[0]; lo.d[1]=p.d[1]; lo.d[2]=p.d[2]; lo.d[3]=p.d[3];
        if(u128_add_carry(&v,&lo,&dgt)) return JI_INTENTS;
        nd++;
        b=jstr_next(&r);
    }
    if(!nd) return JI_INTENTS;
    jws(&sub);
    if(sub.p!=sub.n) return JI_INTENTS;
    u128_t lim; lim.d[0]=0; lim.d[1]=0; lim.d[2]=0; lim.d[3]=0x80000000u; // 2^127
    if(ng){
        if(u128_cmp(&v,&lim)>0) return JI_INTENTS;
        if(u128_is_zero(&v)) ng=0;
    } else {
        u128_t one; u128_one(&one);
        u128_t max; u128_sub_borrow(&max,&lim,&one); // 2^127-1
        if(u128_cmp(&v,&max)>0) return JI_INTENTS;
    }
    *mag=v; *neg=ng;
    return JI_OK;
}
static int n366_puti128(n366out *o, int neg, const u128_t *mag){
    if(neg) return n366_puts(o,"-")?N366_BIG:n366_put128(o,mag);
    return n366_put128(o,mag);
}

// ---- intents (DefusePayload JSON decode) ----
// Decodes the canonical intents.near signed-payload JSON
// (DefusePayload: signer_id, verifying_contract, deadline, nonce,
// intents[]) and the transfer / ft_withdraw / token_diff intents
// (intents/* sources, defuse 0.4.5). Other intent tags report
// unsupported intent. TokenIds validate prefix + segment shape
// (AccountId sub-rules unfetched); amounts are strict Rust-FromStr
// u128/i128; nonce must be base64std of 32 bytes; deadline and ids
// print as-given (RFC3339/AccountId rules unfetched). Unknown fields
// skipped, missing intents = empty (serde defaults). Two passes
// (validate, then stream); reuses borsh_bin, no new buffers.
static const char *jerrstr(int rc){
    switch(rc){
        case JI_INTENTS: return "bad intents";
        case JI_TOKEN: return "bad token";
        case JI_NONCE: return "bad nonce";
        case JI_UNSUP: return "unsupported intent";
        default: return "bad json";
    }
}
// TokenId shape over an open string reader (token-id FromStr, minus
// AccountId sub-validation), streaming the unescaped bytes to o when
// pass. Consumes through JSTR_END.
static int jtok_stream(jstrrd *r, n366out *o){
    // type prefix up to the first ':'
    char typ[8]; int tl=0, bad=0;
    int b;
    for(;;){
        b=jstr_next(r);
        if(b==JSTR_BAD) return JI_JSON;
        if(b==JSTR_END) return JI_TOKEN; // no ':' at all
        if(b==':') break;
        if(tl<7) typ[tl++]=(char)b; else bad=1;
        if(o->pass) put(b);
    }
    typ[tl]=0;
    int nep141=!bad && strcmp(typ,"nep141")==0;
    int nep3=!bad && (strcmp(typ,"nep171")==0||strcmp(typ,"nep245")==0||strcmp(typ,"imt")==0);
    if(!nep141 && !nep3) return JI_TOKEN;
    if(o->pass) put(':');
    // rest: nep141 needs >=1 byte; others need contract ':' token-id
    // with contract non-empty (token may be empty / hold ':').
    size_t n=0; int cpos=-1;
    for(;;){
        b=jstr_next(r);
        if(b==JSTR_BAD) return JI_JSON;
        if(b==JSTR_END) break;
        if(b==':' && !nep141 && cpos<0) cpos=(int)n;
        n++;
        if(o->pass) put(b);
    }
    if(nep141) return n?JI_OK:JI_TOKEN;
    return cpos>0?JI_OK:JI_TOKEN;
}
// Nonce shape over an open string reader: base64std of 32 bytes
// (44 chars, single trailing '='), streamed to o when pass.
static int jnonce_stream(jstrrd *r, n366out *o){
    int b, n=0;
    for(;;){
        b=jstr_next(r);
        if(b==JSTR_BAD) return JI_JSON;
        if(b==JSTR_END) break;
        int alpha=(b>='A'&&b<='Z')||(b>='a'&&b<='z')||(b>='0'&&b<='9')||b=='+'||b=='/';
        if(n<43){ if(!alpha) return JI_NONCE; }
        else if(n==43){ if(b!='=') return JI_NONCE; }
        else return JI_NONCE;
        n++;
        if(o->pass) put(b);
    }
    return n==44?JI_OK:JI_NONCE;
}
// One member step of a token-amount map walk: validates the key shape
// (streaming it to o when pass), then records the value span. Expects
// js at a key string or '}' (first=*first). Returns JI_OK with *val
// set, JI_JSON/JI_TOKEN on failure, or 1 when the map ends.
static int jmap_step(js_t *sub, n366out *o, jspan_t *val, int *first){
    jws(sub);
    if(sub->p>=sub->n) return JI_JSON;
    if(sub->d[sub->p]=='}'){ sub->p++; return 1; }
    if(!*first){
        if(sub->d[sub->p]!=',') return JI_JSON;
        sub->p++; jws(sub);
    }
    *first=0;
    jstrrd r;
    if(jstr_begin(sub,&r)) return JI_JSON;
    int rc=jtok_stream(&r,o);
    if(rc) return rc;
    jws(sub);
    if(sub->p>=sub->n || sub->d[sub->p]!=':') return JI_JSON;
    sub->p++;
    val->start=sub->p;
    if(jval_skip(sub,1)) return JI_JSON;
    val->end=sub->p;
    return JI_OK;
}
// Token-amount map span: validates keys + values, counts to *np.
// is_i128 selects i128 (diff) vs u128 (tokens) values.
static int jmap_count(const uint8_t *base, jspan_t sp, int is_i128, uint32_t *np){
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    n366out no={0};
    jws(&sub);
    if(sub.p>=sub.n || sub.d[sub.p]!='{') return JI_INTENTS;
    sub.p++;
    uint32_t n=0;
    int first=1;
    for(;;){
        jspan_t v; int rc=jmap_step(&sub,&no,&v,&first);
        if(rc==1) break;
        if(rc) return rc;
        v.start+=sp.start; v.end+=sp.start; // to absolute
        if(is_i128){ u128_t m; int ng; if(jspan_i128(base,v,&m,&ng)) return JI_INTENTS; }
        else { u128_t u; if(jspan_u128(base,v,&u)) return JI_INTENTS; }
        n++;
    }
    *np=n;
    return JI_OK;
}
// Print walk (keys + `=` + normalized values, comma-separated). The map
// was count-validated, so this cannot fail on the same input.
static int jmap_print(const uint8_t *base, jspan_t sp, n366out *o, int is_i128){
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    jws(&sub);
    sub.p++; // '{' (validated)
    int first=1, idx=0;
    for(;;){
        jws(&sub);
        if(sub.p<sub.n && sub.d[sub.p]=='}'){ sub.p++; break; }
        if(idx && o->pass) put(',');
        jspan_t v; int rc=jmap_step(&sub,o,&v,&first);
        if(rc==1) break; // unreachable (peeked), kept for safety
        if(rc) return rc;
        v.start+=sp.start; v.end+=sp.start; // to absolute
        idx++;
        if(o->pass) put('=');
        if(is_i128){ u128_t m; int ng;
            if(jspan_i128(base,v,&m,&ng)) return JI_INTENTS;
            if(o->pass){ if(n366_puti128(o,ng,&m)) return JI_INTENTS; }
        } else { u128_t u;
            if(jspan_u128(base,v,&u)) return JI_INTENTS;
            if(o->pass){ if(n366_put128(o,&u)) return JI_INTENTS; }
        }
    }
    return JI_OK;
}

static const char *const JINTENT_KEYS[] =
    {"intent","receiver_id","tokens","token","amount","diff"};
enum { JK_INTENT, JK_RECEIVER, JK_TOKENS, JK_TOKEN, JK_AMOUNT, JK_DIFF };
static const char *const JINTENT_TAGS[] = {"transfer","ft_withdraw","token_diff"};

// One intent element span. Prints `intent[i]: ...` on pass.
static int jint_walk(const uint8_t *base, jspan_t el, n366out *o, uint32_t i){
    js_t sub={base+el.start, el.end-el.start, 0};
    jws(&sub);
    if(sub.p>=sub.n || sub.d[sub.p]!='{') return JI_INTENTS;
    jspan_t sp[6]; uint32_t seen; int rc;
    if((rc=jobj_spans(&sub,JINTENT_KEYS,6,sp,&seen))) return rc;
    for(int k=0;k<6;k++) if(seen&(1u<<k)){ sp[k].start+=el.start; sp[k].end+=el.start; }
    if(!(seen&(1u<<JK_INTENT))) return JI_INTENTS;
    js_t tg={base+sp[JK_INTENT].start, sp[JK_INTENT].end-sp[JK_INTENT].start, 0};
    jws(&tg);
    int tag=jkey_match(&tg,JINTENT_TAGS,3);
    if(tag==JI_JSON) return JI_INTENTS;
    if(tag<0) return JI_UNSUP;
    jws(&tg);
    if(tg.p!=tg.n) return JI_INTENTS;
    if(o->pass){
        char pre[32]; snprintf(pre,sizeof(pre),"intent[%u]: ",i);
        put_str(pre);
    }
    if(tag==0){ // transfer
        if(!(seen&(1u<<JK_RECEIVER)) || !(seen&(1u<<JK_TOKENS))) return JI_INTENTS;
        uint32_t n;
        if((rc=jmap_count(base,sp[JK_TOKENS],0,&n))) return rc;
        if((rc=n366_puts(o,"transfer receiver="))) return JI_INTENTS;
        if((rc=jspan_print(base,sp[JK_RECEIVER],o))) return rc;
        if((rc=n366_puts(o," tokens="))) return JI_INTENTS;
        if((rc=n366_put64(o,n))) return JI_INTENTS;
        if((rc=n366_puts(o,":"))) return JI_INTENTS;
        return jmap_print(base,sp[JK_TOKENS],o,0);
    }
    if(tag==1){ // ft_withdraw
        if(!(seen&(1u<<JK_TOKEN)) || !(seen&(1u<<JK_RECEIVER)) ||
           !(seen&(1u<<JK_AMOUNT))) return JI_INTENTS;
        u128_t a;
        if((rc=jspan_u128(base,sp[JK_AMOUNT],&a))) return rc;
        if((rc=n366_puts(o,"ft-withdraw token="))) return JI_INTENTS;
        if((rc=jspan_print(base,sp[JK_TOKEN],o))) return rc;
        if((rc=n366_puts(o," receiver="))) return JI_INTENTS;
        if((rc=jspan_print(base,sp[JK_RECEIVER],o))) return rc;
        if((rc=n366_puts(o," amount="))) return JI_INTENTS;
        return n366_put128(o,&a)?JI_INTENTS:JI_OK;
    }
    // token_diff
    if(!(seen&(1u<<JK_DIFF))) return JI_INTENTS;
    uint32_t n;
    if((rc=jmap_count(base,sp[JK_DIFF],1,&n))) return rc;
    if((rc=n366_puts(o,"token-diff diff="))) return JI_INTENTS;
    if((rc=n366_put64(o,n))) return JI_INTENTS;
    if((rc=n366_puts(o,":"))) return JI_INTENTS;
    return jmap_print(base,sp[JK_DIFF],o,1);
}
// Nonce span: must be a string of base64std 32 bytes (44 chars +
// '='), streamed to o. Not-a-string → JI_INTENTS, shape → JI_NONCE.
static int jspan_nonce(const uint8_t *base, jspan_t sp, n366out *o){
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    jws(&sub);
    jstrrd r;
    if(jstr_begin(&sub,&r)) return JI_INTENTS;
    int rc=jnonce_stream(&r,o);
    if(rc==JI_JSON) return JI_INTENTS; // unreachable post-validation
    if(rc) return rc;
    jws(&sub);
    return sub.p==sub.n?JI_OK:JI_INTENTS;
}
// The intents array span: validates elements are objects, counts to *np.
static int jarr_count(const uint8_t *base, jspan_t sp, uint32_t *np){
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    jws(&sub);
    if(sub.p>=sub.n || sub.d[sub.p]!='[') return JI_INTENTS;
    sub.p++; jws(&sub);
    uint32_t n=0;
    if(sub.p<sub.n && sub.d[sub.p]==']'){ sub.p++; *np=0; return JI_OK; }
    for(;;){
        if(sub.p>=sub.n || sub.d[sub.p]!='{') return JI_INTENTS;
        if(jval_skip(&sub,1)) return JI_JSON;
        n++;
        jws(&sub);
        if(sub.p>=sub.n) return JI_JSON;
        if(sub.d[sub.p]==','){ sub.p++; jws(&sub); continue; }
        if(sub.d[sub.p]==']'){ sub.p++; break; }
        return JI_JSON;
    }
    *np=n;
    return JI_OK;
}
static const char *const JTOP_KEYS[] =
    {"signer_id","verifying_contract","deadline","nonce","intents"};
enum { JT_SIGNER, JT_VC, JT_DEADLINE, JT_NONCE, JT_INTENTS };
// Full decode: pass 0 validates, pass 1 streams. Returns JI_* code.
static int jintents_top(const uint8_t *base, size_t n, n366out *o){
    js_t js={base,n,0};
    jspan_t sp[5]; uint32_t seen; int rc;
    if((rc=jobj_spans(&js,JTOP_KEYS,5,sp,&seen))) return rc;
    jws(&js);
    if(js.p!=js.n) return JI_JSON;
    if((seen&0xFu)!=0xFu) return JI_INTENTS;
    if((rc=n366_puts(o,"signer: "))) return JI_INTENTS;
    if((rc=jspan_print(base,sp[JT_SIGNER],o))) return rc;
    if((rc=n366_puts(o,"\nverifying-contract: "))) return JI_INTENTS;
    if((rc=jspan_print(base,sp[JT_VC],o))) return rc;
    if((rc=n366_puts(o,"\ndeadline: "))) return JI_INTENTS;
    if((rc=jspan_print(base,sp[JT_DEADLINE],o))) return rc;
    if((rc=n366_puts(o,"\nnonce: "))) return JI_INTENTS;
    if((rc=jspan_nonce(base,sp[JT_NONCE],o))) return rc;
    uint32_t na=0;
    if(seen&(1u<<JT_INTENTS)){
        if((rc=jarr_count(base,sp[JT_INTENTS],&na))) return rc;
    }
    if((rc=n366_puts(o,"\nintents: "))) return JI_INTENTS;
    if((rc=n366_put64(o,na))) return JI_INTENTS;
    if(seen&(1u<<JT_INTENTS)){
        for(uint32_t i=0;i<na;i++){
            if((rc=n366_puts(o,"\n"))) return JI_INTENTS;
            // print element i: re-walk to it (streaming, no span table)
            js_t sub={base+sp[JT_INTENTS].start, sp[JT_INTENTS].end-sp[JT_INTENTS].start, 0};
            jws(&sub);
            sub.p++; jws(&sub); // '['
            for(uint32_t k=0;k<=i;k++){
                size_t vs=sub.p;
                if((rc=jval_skip(&sub,1))) return rc;
                if(k==i){
                    size_t ab=sp[JT_INTENTS].start;
                    jspan_t el={vs+ab,sub.p+ab};
                    if((rc=jint_walk(base,el,o,i))) return rc;
                }
                jws(&sub);
                if(sub.p<sub.n && sub.d[sub.p]==','){ sub.p++; jws(&sub); }
            }
        }
        if((rc=n366_puts(o,"\n"))) return JI_INTENTS;
    } else {
        if((rc=n366_puts(o,"\n"))) return JI_INTENTS;
    }
    return JI_OK;
}
#define JINTENTS_MAX 2048
static void handle_intents(const char *arg){
    char tmp[2048]; cpy_cap(tmp, arg, sizeof(tmp));
    char *toks[4]; int ntok=0;
    char *p=tmp;
    for(;;){
        while(isspace((unsigned char)*p)) p++;
        if(!*p) break;
        if(ntok>=4){ put_str("error (bad op)\n"); return; }
        toks[ntok++]=p;
        while(*p && !isspace((unsigned char)*p)) p++;
        if(*p) *p++=0;
    }
    if(ntok==0){ put_str("error (no input)\n"); return; }
    if(strcmp(toks[0],"dec")!=0){ put_str("error (bad op)\n"); return; }
    if(ntok!=2){ put_str("error (bad op)\n"); return; }
    size_t blen=0;
    if(toks[1][0]=='@'){
        const char *f=file_arg(toks[1]);
        if(!f){ put_str("error (no file)\n"); return; }
        const char *h=f;
        if(h[0]=='0'&&(h[1]=='x'||h[1]=='X')) h+=2;
        size_t hl=strlen(h);
        if(hl%2!=0){ put_str("error (bad hex)\n"); return; }
        if(hl/2>JINTENTS_MAX){ put_str("error (too big)\n"); return; }
        for(size_t i=0;i<hl/2;i++){
            int hi=hex_nibble(h[i*2]), lo=hex_nibble(h[i*2+1]);
            if(hi<0||lo<0){ put_str("error (bad hex)\n"); return; }
            borsh_bin[i]=(hi<<4)|lo;
        }
        blen=hl/2;
    } else if(toks[1][0]=='0'&&(toks[1][1]=='x'||toks[1][1]=='X')){
        const char *h=toks[1]+2;
        size_t hl=strlen(h);
        if(hl%2!=0){ put_str("error (bad hex)\n"); return; }
        if(hl/2>JINTENTS_MAX){ put_str("error (too big)\n"); return; }
        for(size_t i=0;i<hl/2;i++){
            int hi=hex_nibble(h[i*2]), lo=hex_nibble(h[i*2+1]);
            if(hi<0||lo<0){ put_str("error (bad hex)\n"); return; }
            borsh_bin[i]=(hi<<4)|lo;
        }
        blen=hl/2;
    } else {
        blen=strlen(toks[1]);
        if(blen>JINTENTS_MAX){ put_str("error (too big)\n"); return; }
        memcpy(borsh_bin,toks[1],blen);
    }
    if(!utf8_valid(borsh_bin,blen)){ put_str("error (bad utf8)\n"); return; }
    n366out o0={0};
    int rc=jintents_top(borsh_bin,blen,&o0);
    if(rc){ put_str("error ("); put_str(jerrstr(rc)); put_str(")\n"); return; }
    n366out o1={1};
    jintents_top(borsh_bin,blen,&o1);
}

// ---- 1click (1Click quote exact checks) ----
// Verifies a 1Click QuoteResponse (docs/sources/near/oneclick/
// openapi.yaml: Quote/QuoteResponse) against the agent's
// expectations:
//   1click check <quote|0xhex|@file> <recipient> <refund_to>
//       <dest_asset> <min_out> <amount_in> <now> <memo>
// <min_out>/<amount_in>: base-unit integer strings ([+]digits,
// arbitrary precision, compared numerically). <now>: the agent's
// unix seconds (the firmware has no clock). <memo>: the memo the
// deposit will carry: "-" = none, @file/0x = hex, else literal
// (a literal "-" memo must ride @file).
// Prints "ok" or "fail <reasons>" in fixed order: dry deposit
// recipient refund asset amount min_out memo deadline. dry must
// be JSON false (dry quotes have no deposit address); the
// deposit address must be present; memo passes on exact match
// (missing quote memo = empty); the deadline must parse as
// YYYY-MM-DDTHH:MM:SS[.frac]Z (uppercase, leap-aware, fraction
// truncated) and be strictly after <now>. The service signature
// must be present and non-empty (schema-required); its crypto is
// NOT verified here.
// Streaming unescaped compare of a string span vs a C string:
// 1 equal, 0 differ, -1 not a string (spans are validated JSON,
// so no re-validation is needed on mismatch).
static int jspan_eq_str(const uint8_t *base, jspan_t sp, const char *s){
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    jws(&sub);
    jstrrd r;
    if(jstr_begin(&sub,&r)) return -1;
    size_t i=0, sl=strlen(s);
    for(;;){ int b=jstr_next(&r);
        if(b==JSTR_BAD) return -1;
        if(b==JSTR_END) break;
        if(i>=sl || (uint8_t)s[i]!=(uint8_t)b) return 0;
        i++; }
    return i==sl?1:0;
}
// Memo-token validation (no store: the quote owns io_buf by check
// time). 0 ok ("-" or resolvable), -3 no file, -2 bad hex.
static int memo_tok_check(const char *tok){
    if(strcmp(tok,"-")==0) return 0;
    const char *s=tok;
    if(s[0]=='@'){ s=file_arg(s); if(!s) return -3; }
    if(s[0]=='0'&&(s[1]=='x'||s[1]=='X')){
        const char *h=s+2; size_t hl=strlen(h);
        if(hl%2) return -2;
        for(size_t i=0;i<hl;i++) if(hex_nibble(h[i])<0) return -2;
    }
    return 0;
}
// A validated memo token's emptiness ("-" or empty content).
static int memo_tok_empty(const char *tok){
    if(strcmp(tok,"-")==0) return 1;
    const char *s=tok;
    if(s[0]=='@') s=file_arg(s);
    if(s[0]=='0'&&(s[1]=='x'||s[1]=='X')) s+=2;
    return *s==0;
}
// Streaming unescaped compare of a string span vs a validated memo
// token ("-": empty; @file/0x: hex; else bare literal). 1 equal,
// 0 differ, -1 not a string.
static int jspan_eq_memo(const uint8_t *base, jspan_t sp, const char *tok){
    if(strcmp(tok,"-")==0) tok=""; // "-" is empty, never literal
    const char *s=tok;
    if(s[0]=='@') s=file_arg(s);
    int hex=(s[0]=='0'&&(s[1]=='x'||s[1]=='X'));
    const char *body=hex?s+2:s;
    size_t bl=strlen(body);
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    jws(&sub);
    jstrrd r;
    if(jstr_begin(&sub,&r)) return -1;
    size_t i=0;
    for(;;){ int b=jstr_next(&r);
        if(b==JSTR_BAD) return -1;
        if(b==JSTR_END) break;
        int e;
        if(!hex){ if(i>=bl) return 0; e=(uint8_t)body[i++]; }
        else{
            if(i+2>bl) return 0;
            e=(hex_nibble(body[i])<<4)|hex_nibble(body[i+1]); i+=2;
        }
        if(b!=e) return 0;
    }
    return i==bl?1:0;
}
// 1 non-empty string, 0 empty string, -1 not a string.
static int jspan_nonempty(const uint8_t *base, jspan_t sp){
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    jws(&sub);
    jstrrd r;
    if(jstr_begin(&sub,&r)) return -1;
    int b=jstr_next(&r);
    if(b==JSTR_BAD) return -1;
    return b==JSTR_END?0:1;
}
// 1 when the span's trimmed raw bytes equal lit, else 0.
static int jspan_lit(const uint8_t *base, jspan_t sp, const char *lit){
    size_t a=sp.start, b=sp.end;
    while(a<b && (base[a]==' '||base[a]=='\t'||base[a]=='\n'||base[a]=='\r')) a++;
    size_t l=strlen(lit);
    return (b-a==l && memcmp(base+a,lit,l)==0)?1:0;
}
// Normalized digit length of a decimal string span (leading zeros
// stripped; zero has length 0). 0 ok, -1 invalid ([+]digits).
static int jspan_dec_nlen(const uint8_t *base, jspan_t sp, size_t *nlen){
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    jws(&sub);
    jstrrd r;
    if(jstr_begin(&sub,&r)) return -1;
    int b=jstr_next(&r);
    if(b=='+') b=jstr_next(&r);
    if(b==JSTR_END || b==JSTR_BAD || b<'0' || b>'9') return -1;
    size_t total=0, zeros=0;
    for(;;){
        if(b==JSTR_END) break;
        if(b==JSTR_BAD || b<'0' || b>'9') return -1;
        if(total==zeros && b=='0') zeros++;
        total++;
        b=jstr_next(&r);
    }
    jws(&sub);
    if(sub.p!=sub.n) return -1;
    *nlen=total-zeros;
    return 0;
}
// Numeric compare of a decimal string span vs an expectation
// token ([+]digits, arbitrary precision): *cmp = -1/0/1 (span vs
// tok). 0 ok, -1 span invalid, -2 tok invalid.
static int jspan_dec_cmp(const uint8_t *base, jspan_t sp, const char *tok, int *cmp){
    const char *t=tok;
    if(*t=='+') t++;
    if(!*t) return -2;
    for(const char *q=t;*q;q++) if(*q<'0' || *q>'9') return -2;
    while(*t=='0') t++;
    size_t tl=strlen(t), sl;
    if(jspan_dec_nlen(base,sp,&sl)) return -1;
    if(sl!=tl){ *cmp=(sl>tl)?1:-1; return 0; }
    if(sl==0){ *cmp=0; return 0; }
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    jws(&sub);
    jstrrd r;
    jstr_begin(&sub,&r);
    int b=jstr_next(&r);
    if(b=='+') b=jstr_next(&r);
    while(b=='0') b=jstr_next(&r);
    for(size_t i=0;i<sl;i++){
        if(b!=t[i]){ *cmp=(b>t[i])?1:-1; return 0; }
        b=jstr_next(&r);
    }
    *cmp=0;
    return 0;
}
// Days since 1970-01-01 (Howard Hinnant's civil algorithm).
static int64_t days_from_civil(int64_t y, int m, int d){
    y-=m<=2;
    int64_t era=(y>=0?y:y-399)/400;
    int64_t yoe=y-era*400;
    int64_t doy=(153*(m+(m>2?-3:9))+2)/5+d-1;
    int64_t doe=yoe*365+yoe/4-yoe/100+doy;
    return era*146097+doe-719468;
}
// Strict deadline parse: YYYY-MM-DDTHH:MM:SS[.frac]Z, uppercase,
// leap-aware day check, fraction truncated. 0 ok, -1 invalid.
static int jspan_deadline(const uint8_t *base, jspan_t sp, int64_t *unix){
    js_t sub={base+sp.start, sp.end-sp.start, 0};
    jws(&sub);
    jstrrd r;
    if(jstr_begin(&sub,&r)) return -1;
    int d[14], di=0;
    for(int j=0;j<19;j++){
        int b=jstr_next(&r);
        if(b==JSTR_BAD) return -1;
        if(j==4 || j==7){ if(b!='-') return -1; continue; }
        if(j==10){ if(b!='T') return -1; continue; }
        if(j==13 || j==16){ if(b!=':') return -1; continue; }
        if(b<'0' || b>'9') return -1;
        d[di++]=b-'0';
    }
    int b=jstr_next(&r);
    if(b=='.'){
        b=jstr_next(&r);
        if(b==JSTR_BAD || b<'0' || b>'9') return -1;
        do{ b=jstr_next(&r); }while(b>='0' && b<='9');
    }
    if(b!= 'Z') return -1;
    if(jstr_next(&r)!=JSTR_END) return -1;
    jws(&sub);
    if(sub.p!=sub.n) return -1;
    int y=d[0]*1000+d[1]*100+d[2]*10+d[3], mo=d[4]*10+d[5], dy=d[6]*10+d[7];
    int hh=d[8]*10+d[9], mm=d[10]*10+d[11], ss=d[12]*10+d[13];
    if(mo<1 || mo>12 || hh>23 || mm>59 || ss>59) return -1;
    static const uint8_t dim[12]={31,28,31,30,31,30,31,31,30,31,30,31};
    int leap=(y%4==0 && y%100!=0) || y%400==0;
    int last=dim[mo-1]+(mo==2 && leap);
    if(dy<1 || dy>last) return -1;
    *unix=days_from_civil(y,mo,dy)*86400+(int64_t)hh*3600+mm*60+ss;
    return 0;
}
static int parse_u64strict(const char *s, uint64_t *v){
    if(!*s) return -1;
    uint64_t a=0;
    for(const char *q=s;*q;q++){
        if(*q<'0' || *q>'9') return -1;
        unsigned dd=(unsigned)(*q-'0');
        if(a>(0xFFFFFFFFFFFFFFFFull-dd)/10) return -1;
        a=a*10+dd;
    }
    *v=a;
    return 0;
}
static int dec_tok_valid(const char *tok){
    if(*tok=='+') tok++;
    if(!*tok) return -1;
    for(const char *q=tok;*q;q++) if(*q<'0' || *q>'9') return -1;
    return 0;
}
#define J1CLICK_MAX 2048
static void handle_1click(const char *arg){
    char tmp[2048]; cpy_cap(tmp, arg, sizeof(tmp));
    char *toks[10]; int ntok=0;
    char *p=tmp;
    for(;;){
        while(isspace((unsigned char)*p)) p++;
        if(!*p) break;
        if(ntok>=10){ put_str("error (bad op)\n"); return; }
        toks[ntok++]=p;
        while(*p && !isspace((unsigned char)*p)) p++;
        if(*p) *p++=0;
    }
    if(ntok==0){ put_str("error (no input)\n"); return; }
    if(strcmp(toks[0],"check")!=0){ put_str("error (bad op)\n"); return; }
    if(ntok!=9){ put_str("error (bad op)\n"); return; }
    // Agent-side inputs first: malformed expectations are errors.
    if(dec_tok_valid(toks[5])){ put_str("error (bad amount)\n"); return; }
    if(dec_tok_valid(toks[6])){ put_str("error (bad amount)\n"); return; }
    uint64_t now;
    if(parse_u64strict(toks[7],&now)){ put_str("error (bad now)\n"); return; }
    int mmc=memo_tok_check(toks[8]);
    if(mmc==-3){ put_str("error (no file)\n"); return; }
    if(mmc==-2){ put_str("error (bad hex)\n"); return; }
    size_t blen=0;
    if(toks[1][0]=='@'){
        const char *f=file_arg(toks[1]);
        if(!f){ put_str("error (no file)\n"); return; }
        const char *h=f;
        if(h[0]=='0'&&(h[1]=='x'||h[1]=='X')) h+=2;
        size_t hl=strlen(h);
        if(hl%2!=0){ put_str("error (bad hex)\n"); return; }
        if(hl/2>J1CLICK_MAX){ put_str("error (too big)\n"); return; }
        for(size_t i=0;i<hl/2;i++){
            int hi=hex_nibble(h[i*2]), lo=hex_nibble(h[i*2+1]);
            if(hi<0||lo<0){ put_str("error (bad hex)\n"); return; }
            borsh_bin[i]=(hi<<4)|lo;
        }
        blen=hl/2;
    } else if(toks[1][0]=='0'&&(toks[1][1]=='x'||toks[1][1]=='X')){
        const char *h=toks[1]+2;
        size_t hl=strlen(h);
        if(hl%2!=0){ put_str("error (bad hex)\n"); return; }
        if(hl/2>J1CLICK_MAX){ put_str("error (too big)\n"); return; }
        for(size_t i=0;i<hl/2;i++){
            int hi=hex_nibble(h[i*2]), lo=hex_nibble(h[i*2+1]);
            if(hi<0||lo<0){ put_str("error (bad hex)\n"); return; }
            borsh_bin[i]=(hi<<4)|lo;
        }
        blen=hl/2;
    } else {
        blen=strlen(toks[1]);
        if(blen>J1CLICK_MAX){ put_str("error (too big)\n"); return; }
        memcpy(borsh_bin,toks[1],blen);
    }
    if(!utf8_valid(borsh_bin,blen)){ put_str("error (bad utf8)\n"); return; }
    js_t js={borsh_bin,blen,0};
    static const char *top_keys[]={"signature","quoteRequest","quote"};
    jspan_t tsp[3]; uint32_t tseen;
    if(jobj_spans(&js,top_keys,3,tsp,&tseen)){ put_str("error (bad json)\n"); return; }
    jws(&js);
    if(js.p!=js.n){ put_str("error (bad json)\n"); return; }
    if(tseen!=0x7u){ put_str("error (bad quote)\n"); return; }
    if(jspan_nonempty(borsh_bin,tsp[0])!=1){ put_str("error (bad quote)\n"); return; }
    js_t rq={borsh_bin+tsp[1].start, tsp[1].end-tsp[1].start, 0};
    static const char *rq_keys[]={"dry","recipient","refundTo","destinationAsset"};
    jspan_t rsp[4]; uint32_t rseen;
    if(jobj_spans(&rq,rq_keys,4,rsp,&rseen)){ put_str("error (bad quote)\n"); return; }
    for(int i=0;i<4;i++) if(rseen&(1u<<i)){ rsp[i].start+=tsp[1].start; rsp[i].end+=tsp[1].start; }
    js_t qq={borsh_bin+tsp[2].start, tsp[2].end-tsp[2].start, 0};
    static const char *q_keys[]={"depositAddress","depositMemo","amountIn","minAmountOut","deadline"};
    jspan_t qsp[5]; uint32_t qseen;
    if(jobj_spans(&qq,q_keys,5,qsp,&qseen)){ put_str("error (bad quote)\n"); return; }
    for(int i=0;i<5;i++) if(qseen&(1u<<i)){ qsp[i].start+=tsp[2].start; qsp[i].end+=tsp[2].start; }
    int f_dry=1, f_dep=1, f_rec=1, f_ref=1, f_asset=1, f_amt=1, f_min=1, f_memo=1, f_dl=1;
    if((rseen&1u) && jspan_lit(borsh_bin,rsp[0],"false")==1) f_dry=0;
    if((qseen&1u) && jspan_nonempty(borsh_bin,qsp[0])==1) f_dep=0;
    /* Recipient and refund are account ids. A 0x implicit account (the
       P-256 enclave id, 40 hex digits) is over the spill token cap, so the
       host stores it as @spill/<n>. Resolve @file to that text. A bare
       0x account compares as written. */
    const char *rec_tok=toks[2], *ref_tok=toks[3];
    if(rec_tok[0]=='@'){
        rec_tok=file_arg(rec_tok);
        if(!rec_tok){ put_str("error (no file)\n"); return; }
    }
    if(ref_tok[0]=='@'){
        ref_tok=file_arg(ref_tok);
        if(!ref_tok){ put_str("error (no file)\n"); return; }
    }
    if((rseen&2u) && jspan_eq_str(borsh_bin,rsp[1],rec_tok)==1) f_rec=0;
    if((rseen&4u) && jspan_eq_str(borsh_bin,rsp[2],ref_tok)==1) f_ref=0;
    if((rseen&8u) && jspan_eq_str(borsh_bin,rsp[3],toks[4])==1) f_asset=0;
    int c;
    if((qseen&4u) && jspan_dec_cmp(borsh_bin,qsp[2],toks[6],&c)==0 && c==0) f_amt=0;
    if((qseen&8u) && jspan_dec_cmp(borsh_bin,qsp[3],toks[5],&c)==0 && c>=0) f_min=0;
    if(qseen&2u){
        if(jspan_eq_memo(borsh_bin,qsp[1],toks[8])==1) f_memo=0;
    } else if(memo_tok_empty(toks[8])) f_memo=0;
    int64_t dl;
    if((qseen&16u) && jspan_deadline(borsh_bin,qsp[4],&dl)==0 && dl>=0 && (uint64_t)dl>now) f_dl=0;
    if(!(f_dry|f_dep|f_rec|f_ref|f_asset|f_amt|f_min|f_memo|f_dl)){ put_str("ok\n"); return; }
    put_str("fail");
    if(f_dry) put_str(" dry");
    if(f_dep) put_str(" deposit");
    if(f_rec) put_str(" recipient");
    if(f_ref) put_str(" refund");
    if(f_asset) put_str(" asset");
    if(f_amt) put_str(" amount");
    if(f_min) put_str(" min_out");
    if(f_memo) put_str(" memo");
    if(f_dl) put_str(" deadline");
    put('\n');
}

// ---- near help + dispatch (entry from eth.c handle_cmd) ----
void handle_near_help(void){
    put_str(
"sha256 <text|0xhex|'quoted'|@file>\n"
"b58 enc|dec <text|@file>\n"
"amount <decimal> <decimals 0..38>\n"
"ui <raw> <decimals 0..38>\n"
"borsh enc <schema> <values...>\n"
"borsh dec <schema> <hex|@file>\n"
"intents dec <json|0xhex|@file>\n"
"challenge <payload|0xhex|'quoted'|@file>\n"
"webauthn <authHex|@file> <clientJson|0xhex|@file>\n"
"p256acct <64B-key-hex|@file>\n"
"1click check <quote|@file> <recipient> <refund> <asset> <minout> <amountin> <now> <memo|->\n"
"help\n");
}
void handle_near_cmd(const char *op, const char *arg){
#ifdef BURSAR_NEAR
    if(strcmp(op,"amount")==0) handle_amount(arg);
    else if(strcmp(op,"ui")==0) handle_ui(arg);
    else if(strcmp(op,"intents")==0) handle_intents(arg);
    else if(strcmp(op,"1click")==0) handle_1click(arg);
    else if(strcmp(op,"help")==0) handle_near_help();
    else { put_str("error (unknown cmd)\n"); }
#else
    if(strcmp(op,"sha256")==0) handle_sha256(arg);
    else if(strcmp(op,"b58")==0) handle_b58(arg);
    else if(strcmp(op,"amount")==0) handle_amount(arg);
    else if(strcmp(op,"ui")==0) handle_ui(arg);
    else if(strcmp(op,"borsh")==0) handle_borsh(arg);
    else if(strcmp(op,"intents")==0) handle_intents(arg);
    else if(strcmp(op,"challenge")==0) handle_challenge(arg);
    else if(strcmp(op,"webauthn")==0) handle_webauthn(arg);
    else if(strcmp(op,"p256acct")==0) handle_p256acct(arg);
    else if(strcmp(op,"1click")==0) handle_1click(arg);
    else if(strcmp(op,"help")==0) handle_near_help();
    else { put_str("error (unknown cmd)\n"); }
#endif
}
