// stellar ops for the all-chains image, from qr-ops stellar.c @5d20493.
// Entry: handle_stellar_cmd(sub-line) — the lane handle_cmd renamed; eth.c
// strips the `stellar ` prefix first. Shared code (u128/sha256, put,
// hex_nibble, file_arg, cpy_cap) comes from the eth image exactly once.
// Static buffers live in combi_scratch.stellar (nops.h); handlers exclusive.
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <stdint.h>
#include "rt.h"
#include "util.h"
#include "u128.h"
#include "conte/sha256.h"
#include "nops.h"

// Union members (nops.h stellar_scratch_t); sizeof/& keep working.
#define st_line (combi_scratch.stellar.line)
#define raw (combi_scratch.stellar.raw)
#define xdr_out (combi_scratch.stellar.xdr_out)
#define sx_buf (combi_scratch.stellar.sx_buf)
#define sx_tmp (combi_scratch.stellar.sx_tmp)
#define bb (combi_scratch.stellar.bb)
#define fnsave (combi_scratch.stellar.fnsave)
#define xb (combi_scratch.stellar.xb)
#define ah_adsave (combi_scratch.stellar.ah_adsave)
#define netid (combi_scratch.stellar.netid)
#define st_digest (combi_scratch.stellar.digest)
#define qr_mod (combi_scratch.stellar.qr_mod)
#define qr_func (combi_scratch.stellar.qr_func)
#define qr_gexp (combi_scratch.stellar.qr_gexp)
#define qr_glog (combi_scratch.stellar.qr_glog)
#define qr_cw (combi_scratch.stellar.qr_cw)
#define qr_fin (combi_scratch.stellar.qr_fin)
#define qr_tmp (combi_scratch.stellar.qr_tmp)
#define stkey_tmp (combi_scratch.stellar.stkey_tmp)
#define ADSAVE_0 (combi_scratch.stellar.adsave_exec)
#define ADSAVE_1 (combi_scratch.stellar.adsave_pre)
#define ADSAVE_2 (combi_scratch.stellar.adsave_fn)
#define ADSAVE_3 (combi_scratch.stellar.adsave_acb)
#define ADSAVE_4 (combi_scratch.stellar.adsave_del)

// Resolve tok through @file when it starts with '@'. Returns the text or
// NULL (no file); *isfile reports whether a lookup happened.
static const char *resolve_tok(const char *tok, int *isfile){
    if(tok[0]=='@'){ *isfile=1; return file_arg(tok); }
    *isfile=0;
    return tok;
}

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
    char *e=*t2; while(*e && !isspace((unsigned char)*e)) e++; *e=0;
    return 0;
}

// ---- base32 (RFC 4648, uppercase, no padding) + CRC16-XModem ----
static const char B32A[]="ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
static int b32_val(char c){
    if(c>='A'&&c<='Z') return c-'A';
    if(c>='2'&&c<='7') return c-'2'+26;
    return -1;
}
// out must hold ((len+4)/5)*8+1. Returns chars written (no NUL).
static size_t b32_enc(char *out, const uint8_t *in, size_t len){
    size_t n=0; unsigned acc=0; int bits=0;
    for(size_t i=0;i<len;i++){
        acc=(acc<<8)|in[i]; bits+=8;
        while(bits>=5){ bits-=5; out[n++]=B32A[(acc>>bits)&31]; }
    }
    if(bits>0) out[n++]=B32A[(acc<<(5-bits))&31];
    return n;
}
// Strict decode mirroring the SDK path exactly: the SDK pads the input
// to a multiple of 8, runs binascii (casefold=False), then requires the
// padded input to equal the re-encoded output. Trailing '=' is accepted
// exactly when binascii accepts it: with D data chars and Lp the padded
// length, the last quantum holds D%8 data chars, which must be one of
// {0,2,4,5,7} with the matching pad count (0,6,4,3,1). Returns bytes
// written, or -1 on any error.
static int b32_dec(uint8_t *out, size_t ocap, const char *s){
    size_t len=strlen(s);
    if(len==0) return -1;
    size_t dlen=len;
    while(dlen>0 && s[dlen-1]=='=') dlen--;
    for(size_t i=0;i<dlen;i++) if(b32_val(s[i])<0) return -1;
    for(size_t i=dlen;i<len;i++) if(s[i]!='=') return -1; // '=' only trails
    size_t lp=len+((8-len%8)%8); // the SDK's re-pad
    size_t pads=lp-dlen, d8=dlen%8;
    size_t need;
    if(d8==0) need=0; else if(d8==2) need=6; else if(d8==4) need=4;
    else if(d8==5) need=3; else if(d8==7) need=1; else return -1;
    if(pads!=need) return -1;
    size_t want=dlen/8*5+(d8==0?0:d8==2?1:d8==4?2:d8==5?3:4);
    if(want>ocap||want==0) return -1;
    size_t n=0; unsigned acc=0; int bits=0;
    for(size_t i=0;i<dlen;i++){
        acc=(acc<<5)| (unsigned)b32_val(s[i]); bits+=5;
        if(bits>=8){ bits-=8; out[n++]=(uint8_t)((acc>>bits)&0xFF); }
    }
    // Trailing pad bits must be zero (the SDK's re-encode check; with
    // valid padding structure this is equivalent to re-encoding).
    if(bits>0 && (acc & ((1u<<bits)-1))!=0) return -1;
    if(n!=want) return -1;
    return (int)n;
}

static uint16_t crc16_xmodem(const uint8_t *d, size_t len){
    uint16_t crc=0;
    for(size_t i=0;i<len;i++){
        crc^=(uint16_t)d[i]<<8;
        for(int k=0;k<8;k++) crc=(crc&0x8000)?(uint16_t)((crc<<1)^0x1021):(uint16_t)(crc<<1);
    }
    return crc;
}

// ---- strkey ----
// Version bytes (stellar_sdk/strkey.py _VersionByte): G 0x30, C 0x10,
// M 0x60, B 0x08. Payloads: G/C 32 bytes; M key(32)+id-be64; B 0x00+hash.
#define SK_G 0x30
#define SK_C 0x10
#define SK_M 0x60
#define SK_B 0x08
#define SK_L 0x58
#define SK_W 0xB0

static void put_hex(const uint8_t *b, size_t n){
    for(size_t i=0;i<n;i++) put_hex_byte(b[i]);
}

// Parse 0x-optional hex into out (cap bytes). Returns byte count or -1.
static int parse_hex_bytes(uint8_t *out, size_t cap, const char *s){
    if(s[0]=='0'&&(s[1]=='x'||s[1]=='X')) s+=2;
    size_t hl=strlen(s);
    if(hl==0||hl%2!=0) return -1;
    if(hl/2>cap) return -1;
    for(size_t i=0;i<hl/2;i++){
        int hi=hex_nibble(s[i*2]), lo=hex_nibble(s[i*2+1]);
        if(hi<0||lo<0) return -1;
        out[i]=(uint8_t)((hi<<4)|lo);
    }
    return (int)(hl/2);
}

static void strkey_enc(uint8_t ver, const uint8_t *payload, size_t plen){
    uint8_t body[1+40], full[1+40+2];
    body[0]=ver; memcpy(body+1,payload,plen);
    uint16_t crc=crc16_xmodem(body,1+plen);
    memcpy(full,body,1+plen);
    full[1+plen]=(uint8_t)(crc&0xFF); full[1+plen+1]=(uint8_t)(crc>>8);
    char txt[72]; size_t n=b32_enc(txt,full,1+plen+2);
    for(size_t i=0;i<n;i++) put(txt[i]);
    put('\n');
}

// Decode one strkey of the expected version. out gets the payload
// (without version/checksum); returns payload length or -1/-2/-3/-4 for
// bad addr/prefix/length/checksum.
static int strkey_dec(uint8_t ver, uint8_t *out, const char *s){
    if(!*s) return -2; // empty decodes to empty: SDK fails the version byte
    // Static: worst case is @file content (4093 chars -> 2558 bytes).
    // The buffer must fit everything, so overlong inputs fail (bad
    // length) like the SDK instead of (bad addr) on a short buffer.

    int n=b32_dec(raw,sizeof(raw),s);
    if(n<0) return -1;
    if(raw[0]!=ver) return -2;
    if(n<3) return -3;
    size_t plen=(size_t)n-3; // minus version + 2 checksum bytes
    if(ver==SK_M||ver==SK_W){ if(plen!=40) return -3; }
    else if(ver==SK_B){ if(plen!=33||raw[1]!=0) return -3; }
    else { if(plen!=32) return -3; }
    uint16_t crc=crc16_xmodem(raw,(size_t)n-2);
    if(raw[n-2]!=(uint8_t)(crc&0xFF)||raw[n-1]!=(uint8_t)(crc>>8)) return -4;
    memcpy(out,raw+1,plen);
    return (int)plen;
}

static int parse_u64_dec(const char *s, uint64_t *out){
    if(!*s) return -1;
    uint64_t v=0;
    while(*s){
        if(!isdigit((unsigned char)*s)) return -1;
        unsigned d=(unsigned)(*s++-'0');
        if(v>(UINT64_MAX-d)/10) return -1;
        v=v*10+d;
    }
    *out=v;
    return 0;
}

static void handle_strkey(const char *arg){
    char *tmp = stkey_tmp; cpy_cap(tmp, arg, sizeof(stkey_tmp));
    char *p=tmp;
    while(isspace((unsigned char)*p)) p++;
    char *op=p;
    while(*p && !isspace((unsigned char)*p)) p++;
    if(*p) *p++=0;
    while(isspace((unsigned char)*p)) p++;
    if(!*op){ put_str("error (no input)\n"); return; }
    if(strcmp(op,"enc")==0){
        char *t1=p;
        while(*p && !isspace((unsigned char)*p)) p++;
        if(*p) *p++=0;
        while(isspace((unsigned char)*p)) p++;
        char *t2=p;
        while(*p && !isspace((unsigned char)*p)) p++;
        if(*p) *p++=0;
        while(isspace((unsigned char)*p)) p++;
        char *t3=p;
        { char *e=t3; while(*e && !isspace((unsigned char)*e)) e++;
          char *f=e; while(isspace((unsigned char)*f)) f++;
          if(*f){ put_str("error (bad op)\n"); return; }
          *e=0; }
        if(!*t1||!*t2){ put_str("error (no input)\n"); return; }
        uint8_t ver;
        if(strcmp(t1,"G")==0) ver=SK_G;
        else if(strcmp(t1,"C")==0) ver=SK_C;
        else if(strcmp(t1,"M")==0) ver=SK_M;
        else { put_str("error (bad op)\n"); return; }
        int isf=0; const char *hx=resolve_tok(t2,&isf);
        if(!hx){ put_str("error (no file)\n"); return; }
        uint8_t key[32];
        if(parse_hex_bytes(key,sizeof(key),hx)!=32){ put_str("error (bad hex)\n"); return; }
        if(ver==SK_M){
            if(!*t3){ put_str("error (no input)\n"); return; }
            uint64_t id=0;
            if(parse_u64_dec(t3,&id)!=0){ put_str("error (bad dec)\n"); return; }
            uint8_t pay[40];
            memcpy(pay,key,32);
            for(int i=0;i<8;i++) pay[32+i]=(uint8_t)(id>>(56-8*i));
            strkey_enc(ver,pay,40);
        } else {
            if(*t3){ put_str("error (bad op)\n"); return; }
            strkey_enc(ver,key,32);
        }
        return;
    }
    if(strcmp(op,"dec")==0){
        while(isspace((unsigned char)*p)) p++;
        char *t1=p;
        { char *e=t1; while(*e && !isspace((unsigned char)*e)) e++;
          char *f=e; while(isspace((unsigned char)*f)) f++;
          if(*f){ put_str("error (bad op)\n"); return; }
          *e=0; }
        if(!*t1){ put_str("error (no input)\n"); return; }
        int isf=0; const char *s=resolve_tok(t1,&isf);
        if(!s){ put_str("error (no file)\n"); return; }
        uint8_t ver;
        if(s[0]=='G') ver=SK_G;
        else if(s[0]=='C') ver=SK_C;
        else if(s[0]=='M') ver=SK_M;
        else { put_str("error (bad prefix)\n"); return; }
        uint8_t pay[40];
        int rc=strkey_dec(ver,pay,s);
        if(rc==-1){ put_str("error (bad addr)\n"); return; }
        if(rc==-2){ put_str("error (bad prefix)\n"); return; }
        if(rc==-3){ put_str("error (bad length)\n"); return; }
        if(rc==-4){ put_str("error (bad checksum)\n"); return; }
        put((int)s[0]); put(' '); put_hex(pay,32);
        if(ver==SK_M){
            uint64_t id=0;
            for(int i=0;i<8;i++) id=(id<<8)|pay[32+i];
            char d[24]; int n=0;
            if(id==0) d[n++]='0';
            else { char t[24]; int m=0; while(id){ t[m++]=(char)('0'+id%10); id/=10; } while(m) d[n++]=t[--m]; }
            d[n]=0; put(' '); put_str(d);
        }
        put('\n');
        return;
    }
    put_str("error (bad op)\n");
}

// ---- amount (SEP-41 i128 scaled) ----
// rv32 has no __int128, so i128 is sign + u128 magnitude (sol's u128.c).
static u128_t POW10_39[39];
static int pow_init=0;
static void pow_ensure(void){
    if(pow_init) return;
    u128_one(&POW10_39[0]);
    for(int i=1;i<39;i++){ POW10_39[i]=POW10_39[i-1]; u128_macc_small(&POW10_39[i],10,0); }
    pow_init=1;
}
static const u128_t LIM_POS={{0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0x7FFFFFFFu}}; // 2^127-1
static const u128_t LIM_NEG={{0u,0u,0u,0x80000000u}}; // 2^127

// Strict i128 decimal: [+-]?digits, range-checked. 0 ok, -1 bad.
// "-0" normalises to 0 (matches Python int()).
static int parse_i128_dec(const char *s, int *neg, u128_t *mag){
    int ng=0;
    if(*s=='+'||*s=='-'){ ng=*s=='-'; s++; }
    if(!isdigit((unsigned char)*s)) return -1;
    char dig[128]; size_t n=0;
    while(isdigit((unsigned char)*s)){
        if(n>=sizeof(dig)-1) return -1;
        dig[n++]=*s++;
    }
    if(*s) return -1;
    dig[n]=0;
    if(!u128_dec_fits(dig)) return -1;
    if(u128_parse_dec(mag,dig)!=0) return -1;
    if(u128_cmp(mag,ng?&LIM_NEG:&LIM_POS)>0) return -1;
    *neg=(ng&&!u128_is_zero(mag))?1:0;
    return 0;
}

static void put_i128_dec(int neg, const u128_t *mag){
    char d[64]; u128_to_dec(mag,d);
    if(neg) put('-');
    put_str(d);
}

static int parse_dec_n(const char *s, int *out, int himax){
    while(isspace((unsigned char)*s)) s++;
    if(!isdigit((unsigned char)*s)) return -1;
    long v=0;
    while(isdigit((unsigned char)*s)){ v=v*10+(*s++-'0'); if(v>100) return -2; }
    while(isspace((unsigned char)*s)) s++;
    if(*s) return -1;
    if(v<0||v>himax) return -2;
    *out=(int)v;
    return 0;
}

// Decimal string -> raw = value * 10^dec (i128). -1 bad dec,
// -3 precision (fraction digits exceed dec), -4 overflow.
static int scale_decimal_i128(const char *s, int dec, int *neg, u128_t *mag){
    int ng=0;
    if(*s=='+'||*s=='-'){ ng=*s=='-'; s++; }
    const char *ipp=s;
    while(isdigit((unsigned char)*s)) s++;
    size_t ilen=(size_t)(s-ipp);
    const char *fp=NULL; size_t flen=0;
    if(*s=='.'){ s++; fp=s; while(isdigit((unsigned char)*s)) s++; flen=(size_t)(s-fp); }
    if(*s) return -1;
    if(ilen==0&&flen==0) return -1;
    if(ilen>64||flen>64) return -1;
    if((int)flen>dec) return -3;
    const u128_t *lim=ng?&LIM_NEG:&LIM_POS;
    char dig[128]; size_t n=0;
    for(size_t i=0;i<ilen;i++) dig[n++]=ipp[i];
    dig[n]=0;
    u128_t v;
    if(n==0) u128_zero(&v);
    else {
        if(!u128_dec_fits(dig)||u128_parse_dec(&v,dig)!=0) return -4;
        if(u128_cmp(&v,lim)>0) return -4;
    }
    // v *= 10^dec, overflow-checked against lim (not just u128).
    u256prod_t pr;
    u128_mul_full(&pr,&v,&POW10_39[dec]);
    if(!u256prod_high_is_zero(&pr)) return -4;
    u128_t vs; memcpy(&vs,pr.d,16);
    if(u128_cmp(&vs,lim)>0) return -4;
    u128_t f; u128_zero(&f);
    for(size_t i=0;i<flen;i++) u128_macc_small(&f,10,(uint32_t)(fp[i]-'0'));
    if(flen<(size_t)dec){
        u128_mul_full(&pr,&f,&POW10_39[dec-flen]);
        if(!u256prod_high_is_zero(&pr)) return -4;
        u128_t fs; memcpy(&fs,pr.d,16);
        f=fs;
    }
    u128_t r;
    if(u128_add_carry(&r,&vs,&f)) return -4;
    if(u128_cmp(&r,lim)>0) return -4;
    *mag=r;
    *neg=(ng&&!u128_is_zero(&r))?1:0;
    return 0;
}

static void handle_amount(const char *arg){
    pow_ensure();
    char tmp[256]; cpy_cap(tmp, arg, sizeof(tmp));
    char *t1,*t2;
    int sr=split_two(tmp,&t1,&t2);
    if(sr==-1){ put_str("error (no input)\n"); return; }
    if(sr==-2){ put_str("error (bad dec)\n"); return; }
    int dec=0, pr=parse_dec_n(t2,&dec,38);
    if(pr==-1){ put_str("error (bad dec)\n"); return; }
    if(pr==-2){ put_str("error (range)\n"); return; }
    int neg=0; u128_t v;
    int rc=scale_decimal_i128(t1,dec,&neg,&v);
    if(rc==-1){ put_str("error (bad dec)\n"); return; }
    if(rc==-3){ put_str("error (precision)\n"); return; }
    if(rc==-4){ put_str("error (overflow)\n"); return; }
    put_i128_dec(neg,&v); put('\n');
}

static void handle_unamount(const char *arg){
    pow_ensure();
    char tmp[256]; cpy_cap(tmp, arg, sizeof(tmp));
    char *t1,*t2;
    int sr=split_two(tmp,&t1,&t2);
    if(sr==-1){ put_str("error (no input)\n"); return; }
    if(sr==-2){ put_str("error (bad dec)\n"); return; }
    int neg=0; u128_t u;
    if(parse_i128_dec(t1,&neg,&u)!=0){ put_str("error (bad dec)\n"); return; }
    int dec=0, pr=parse_dec_n(t2,&dec,38);
    if(pr==-1){ put_str("error (bad dec)\n"); return; }
    if(pr==-2){ put_str("error (range)\n"); return; }
    u128_t ip,fp;
    u128_divmod(&ip,&fp,&u,&POW10_39[dec]);
    if(neg) put('-');
    char ibuf[64]; u128_to_dec(&ip,ibuf); put_str(ibuf);
    if(dec>0 && !u128_is_zero(&fp)){
        char fbuf[40];
        u128_t t=fp;
        for(int i=dec-1;i>=0;i--){
            u128_t q;
            uint32_t r=u128_divmod_small(&q,&t,10);
            t=q; fbuf[i]=(char)('0'+r);
        }
        int fl=dec;
        while(fl>0 && fbuf[fl-1]=='0') fl--;
        put('.');
        for(int i=0;i<fl;i++) put(fbuf[i]);
    }
    put('\n');
}

// ---- xdr ----
// S-expr <-> XDR for Soroban values/entries (layouts from Stellar-*.x at
// stellar-xdr 4f524bba; oracle: stellar-sdk 17.0.0). Both directions run
// two passes so error precedence is deterministic: encode validates the
// whole form (bad val) before measuring (too long); decode validates the
// whole XDR before printing a byte. Depth counts every consumed '(' (or
// every printed one) uniformly; cap 24 (the stack is 4 KB).
#define XDR_CAP 2048
#define SX_CAP 2048
// Depth cap 16: each codec level costs ~176 B of the 4 KB stack
// (measured with -fstack-usage); 16 levels ≈ 2.8 KB worst case with
// handle_cmd's static line. Realistic auth trees stay under ~10.
#define XDR_DEPTH 16


// Atom/quoted scratch. Sequential-consumption discipline: a value is
// fully consumed (written or measured) before the next atom is read,
// so sharing one buffer across recursion levels is safe.


typedef struct { uint8_t *p, *end; size_t count; } xw_t;
static int xw_u32(xw_t *w, uint32_t v, int measure){
    if(measure){ w->count+=4; return 0; }
    if(w->p+4>w->end) return -1;
    w->p[0]=(uint8_t)(v>>24); w->p[1]=(uint8_t)(v>>16);
    w->p[2]=(uint8_t)(v>>8); w->p[3]=(uint8_t)v; w->p+=4; return 0;
}
static int xw_u64(xw_t *w, uint64_t v, int measure){
    if(measure){ w->count+=8; return 0; }
    if(w->p+8>w->end) return -1;
    for(int i=0;i<8;i++) w->p[i]=(uint8_t)(v>>(56-8*i));
    w->p+=8; return 0;
}
static int xw_data(xw_t *w, const uint8_t *d, size_t n, int measure){
    size_t pad=(4-n%4)%4;
    if(measure){ w->count+=n+pad; return 0; }
    if((size_t)(w->end-w->p)<n+pad) return -1;
    memcpy(w->p,d,n); memset(w->p+n,0,pad); w->p+=n+pad; return 0;
}
static int xw_var(xw_t *w, const uint8_t *d, size_t n, int measure){
    if(n>0xFFFFFFF0u) return -1;
    if(xw_u32(w,(uint32_t)n,measure)) return -1;
    return xw_data(w,d,n,measure);
}
static int xw_u128(xw_t *w, const u128_t *v, int measure){
    if(measure){ w->count+=16; return 0; }
    if(w->p+16>w->end) return -1;
    for(int i=3;i>=0;i--){
        w->p[0]=(uint8_t)(v->d[i]>>24); w->p[1]=(uint8_t)(v->d[i]>>16);
        w->p[2]=(uint8_t)(v->d[i]>>8); w->p[3]=(uint8_t)v->d[i]; w->p+=4;
    }
    return 0;
}

// Lexer over the sexpr. Returns 0 ok, -2 bad val.
typedef struct { const char *p; int depth; } sx_t;
static void sx_ws(sx_t *s){
    while(*s->p==' '||*s->p=='\t'||*s->p=='\n'||*s->p=='\r') s->p++;
}
static int sx_open(sx_t *s){ // consume '(' and count depth
    sx_ws(s);
    if(*s->p!='(') return -2;
    s->p++; s->depth++;
    if(s->depth>XDR_DEPTH) return -2;
    return 0;
}
static int sx_close(sx_t *s){
    sx_ws(s);
    if(*s->p!=')') return -2;
    s->p++; s->depth--; return 0;
}
// Bare atom into out (cap, NUL-terminated). Empty, quoted, overlong: -2.
static int sx_atom(sx_t *s, char *out, size_t cap){
    sx_ws(s);
    const char *q=s->p;
    while(*q&&*q!=' '&&*q!='\t'&&*q!='\n'&&*q!='\r'&&*q!='('&&*q!=')'&&*q!='"') q++;
    size_t n=(size_t)(q-s->p);
    if(n==0||n+1>cap) return -2;
    memcpy(out,s->p,n); out[n]=0; s->p=q;
    return 0;
}
// Quoted string with \" \\ \n \t \r \xNN escapes into out. -2 on bad
// escape, unterminated, or over-cap. Returns length via *lenp.
static int sx_quoted(sx_t *s, uint8_t *out, size_t cap, size_t *lenp){
    sx_ws(s);
    if(*s->p!='"') return -2;
    s->p++;
    size_t n=0;
    for(;;){
        char c=*s->p;
        if(c==0) return -2;
        if(c=='"'){ s->p++; break; }
        if(n>=cap) return -2;
        if(c=='\\'){
            s->p++; char e=*s->p;
            if(e=='"') out[n++]='"';
            else if(e=='\\') out[n++]='\\';
            else if(e=='n') out[n++]='\n';
            else if(e=='t') out[n++]='\t';
            else if(e=='r') out[n++]='\r';
            else if(e=='x'){
                int hi=hex_nibble(s->p[1]), lo=hex_nibble(s->p[2]);
                if(hi<0||lo<0) return -2;
                out[n++]=(uint8_t)((hi<<4)|lo); s->p+=2;
            }
            else return -2;
            if(e) s->p++;
            else return -2;
        } else { out[n++]=(uint8_t)c; s->p++; }
    }
    *lenp=n;
    return 0;
}

// Strict unsigned decimal from a NUL atom with a u64 limit check.
static int sx_u64lim(const char *a, uint64_t lim, uint64_t *out){
    if(!*a) return -2;
    uint64_t v=0;
    while(*a){
        if(!isdigit((unsigned char)*a)) return -2;
        unsigned d=(unsigned)(*a++-'0');
        if(v>(lim-d)/10) return -2;
        v=v*10+d;
    }
    *out=v; return 0;
}
// Strict signed decimal: no '+', '-' only when allowneg.
static int sx_i64(const char *a, int64_t *out){
    int neg=0;
    if(*a=='-'){ neg=1; a++; }
    uint64_t m=0;
    if(sx_u64lim(a,neg?9223372036854775808ULL:9223372036854775807ULL,&m)) return -2;
    if(neg) *out=(m==9223372036854775808ULL)?((int64_t)0x8000000000000000ULL):-(int64_t)m;
    else *out=(int64_t)m;
    return 0;
}
static int xe_u128_atom(const char *a, xw_t *w, int measure){
    for(const char *q=a;*q;q++) if(!isdigit((unsigned char)*q)) return -2;
    if(!*a) return -2;
    u128_t v;
    if(!u128_dec_fits(a)||u128_parse_dec(&v,a)!=0) return -2;
    if(xw_u128(w,&v,measure)) return -1;
    return 0;
}
static int xe_i128_atom(const char *a, xw_t *w, int measure){
    int ng=0; const char *m=a;
    if(*m=='-'){ ng=1; m++; }
    if(!*m) return -2;
    for(const char *q=m;*q;q++) if(!isdigit((unsigned char)*q)) return -2;
    u128_t v;
    if(!u128_dec_fits(m)||u128_parse_dec(&v,m)!=0) return -2;
    const u128_t *lim=ng?&LIM_NEG:&LIM_POS;
    if(u128_cmp(&v,lim)>0) return -2;
    if(ng&&!u128_is_zero(&v)){ u128_t z,t; u128_zero(&z); u128_sub_borrow(&t,&z,&v); v=t; }
    if(xw_u128(w,&v,measure)) return -1;
    return 0;
}

// Encode one SCAddress from a bare strkey atom. -2 bad val, -1 too long.
static int xe_addr_atom(const char *a, xw_t *w, int measure){
    uint8_t ver;
    int disc;
    if(a[0]=='G'){ ver=SK_G; disc=0; }
    else if(a[0]=='C'){ ver=SK_C; disc=1; }
    else if(a[0]=='M'){ ver=SK_M; disc=2; }
    else if(a[0]=='B'){ ver=SK_B; disc=3; }
    else if(a[0]=='L'){ ver=SK_L; disc=4; }
    else if(a[0]=='W'){ ver=SK_W; disc=5; }
    else return -2;
    uint8_t pay[40];
    int rc=strkey_dec(ver,pay,a);
    if(rc<0) return -2;
    if(xw_u32(w,(uint32_t)disc,measure)) return -1;
    if(disc==0){ // account: keytype 0 + uint256
        if(xw_u32(w,0,measure)) return -1;
        return xw_data(w,pay,32,measure)?-1:0;
    }
    if(disc==1||disc==4) return xw_data(w,pay,32,measure)?-1:0; // contract, pool
    if(disc==3){ // claimable balance: V0 + hash
        if(xw_u32(w,0,measure)) return -1;
        return xw_data(w,pay+1,32,measure)?-1:0;
    }
    // muxed account / muxed contract: id first, then key (XDR order).
    uint64_t id=0;
    for(int i=0;i<8;i++) id=(id<<8)|pay[32+i];
    if(xw_u64(w,id,measure)) return -1;
    return xw_data(w,pay,32,measure)?-1:0;
}

static int xe_val(sx_t *s, xw_t *w, int measure); // fwd

static int xe_exec(sx_t *s, xw_t *w, int measure){
    if(sx_open(s)) return -2;
    char head[32];
    if(sx_atom(s,head,sizeof(head))) return -2;
    int rc=-2;
    if(strcmp(head,"wasm")==0){
        char *hx=(char*)sx_tmp;
        if(sx_atom(s,hx,SX_CAP+1)) return -2;
        uint8_t h[32];
        if(parse_hex_bytes(h,sizeof(h),hx)!=32) return -2;
        if(xw_u32(w,0,measure)) return -1;
        rc=xw_data(w,h,32,measure)?-1:0;
    } else if(strcmp(head,"stellar-asset")==0){
        if(xw_u32(w,1,measure)) return -1;
        rc=0;
    } else if(strcmp(head,"external-ref")==0){
        char *ad=(char*)sx_tmp;
        if(sx_atom(s,ad,SX_CAP+1)) return -2;
        // Tag next would clobber ad: consume the address first.
        // (Two-part save: stash the atom length, re-derive after tag.)
        size_t adn=strlen(ad)+1;
        if(adn>sizeof(sx_tmp)) return -2;

        if(adn>sizeof(ADSAVE_0)) return -2;
        memcpy(ADSAVE_0,ad,adn);
        size_t tagn=0;
        if(sx_quoted(s, sx_tmp, SX_CAP, &tagn)) return -2;
        if(xw_u32(w,2,measure)) return -1;
        rc=xe_addr_atom(ADSAVE_0,w,measure);
        if(rc==0) rc=xw_var(w,sx_tmp,tagn,measure)?-1:0;
    }
    if(rc==0) rc=sx_close(s);
    return rc;
}

static const char *const ERR_NAMES[10]={
    "contract","wasm","context","storage","object",
    "crypto","events","budget","value","auth"
};

static int xe_val(sx_t *s, xw_t *w, int measure){
    if(sx_open(s)) return -2;
    char head[32];
    if(sx_atom(s,head,sizeof(head))) return -2;
    int rc=-2;
    char *at=(char*)sx_tmp;
    if(strcmp(head,"bool")==0){
        if(sx_atom(s,at,SX_CAP+1)) return -2;
        int b;
        if(strcmp(at,"true")==0) b=1; else if(strcmp(at,"false")==0) b=0; else return -2;
        if(xw_u32(w,0,measure)) return -1;
        rc=xw_u32(w,(uint32_t)b,measure)?-1:0;
    } else if(strcmp(head,"void")==0){
        rc=xw_u32(w,1,measure)?-1:0;
    } else if(strcmp(head,"error")==0){
        char ty[16];
        if(sx_atom(s,ty,sizeof(ty))) return -2;
        int t=-1;
        for(int i=0;i<10;i++) if(strcmp(ty,ERR_NAMES[i])==0) t=i;
        if(t<0) return -2;
        if(sx_atom(s,at,SX_CAP+1)) return -2;
        uint64_t code=0;
        if(sx_u64lim(at,t==0?0xFFFFFFFFu:9,&code)) return -2;
        if(xw_u32(w,2,measure)) return -1;
        if(xw_u32(w,(uint32_t)t,measure)) return -1;
        rc=xw_u32(w,(uint32_t)code,measure)?-1:0;
    } else if(strcmp(head,"u32")==0||strcmp(head,"i32")==0){
        int sg=head[0]=='i';
        if(sx_atom(s,at,SX_CAP+1)) return -2;
        int disc=sg?4:3;
        uint64_t m=0; int ng=0; const char *d=at;
        if(*d=='-'){ if(!sg) return -2; ng=1; d++; }
        if(sx_u64lim(d,ng?2147483648ULL:sg?2147483647ULL:4294967295ULL,&m)) return -2;
        uint32_t v=ng?(uint32_t)(0u-(uint32_t)m):(uint32_t)m;
        if(xw_u32(w,(uint32_t)disc,measure)) return -1;
        rc=xw_u32(w,v,measure)?-1:0;
    } else if(strcmp(head,"u64")==0||strcmp(head,"i64")==0||
              strcmp(head,"time")==0||strcmp(head,"dur")==0){
        int sg=strcmp(head,"i64")==0;
        int disc=!strcmp(head,"u64")?5:!strcmp(head,"i64")?6:!strcmp(head,"time")?7:8;
        if(sx_atom(s,at,SX_CAP+1)) return -2;
        int64_t sv=0; uint64_t v=0;
        if(sg){ if(sx_i64(at,&sv)) return -2; v=(uint64_t)sv; }
        else { if(sx_u64lim(at,0xFFFFFFFFFFFFFFFFULL,&v)) return -2; }
        if(xw_u32(w,(uint32_t)disc,measure)) return -1;
        rc=xw_u64(w,v,measure)?-1:0;
    } else if(strcmp(head,"u128")==0){
        if(sx_atom(s,at,SX_CAP+1)) return -2;
        if(xw_u32(w,9,measure)) return -1;
        rc=xe_u128_atom(at,w,measure);
    } else if(strcmp(head,"i128")==0){
        if(sx_atom(s,at,SX_CAP+1)) return -2;
        if(xw_u32(w,10,measure)) return -1;
        rc=xe_i128_atom(at,w,measure);
    } else if(strcmp(head,"u256")==0||strcmp(head,"i256")==0){
        int disc=head[0]=='u'?11:12;
        if(sx_atom(s,at,SX_CAP+1)) return -2;
        uint8_t h[32];
        if(parse_hex_bytes(h,sizeof(h),at)!=32) return -2;
        if(xw_u32(w,(uint32_t)disc,measure)) return -1;
        rc=xw_data(w,h,32,measure)?-1:0;
    } else if(strcmp(head,"bytes")==0){
        if(sx_atom(s,at,SX_CAP+1)) return -2;

        int n;
        if(strcmp(at,"0x")==0||strcmp(at,"0X")==0) n=0; // empty round-trips
        else { n=parse_hex_bytes(bb,sizeof(bb),at); if(n<0) return -2; }
        if(xw_u32(w,13,measure)) return -1;
        rc=xw_var(w,bb,(size_t)n,measure)?-1:0;
    } else if(strcmp(head,"string")==0||strcmp(head,"symbol")==0||strcmp(head,"executable-tag")==0){
        int disc=head[1]=='t'?14:head[1]=='y'?15:22;
        size_t qn=0;
        if(sx_quoted(s,sx_tmp,SX_CAP,&qn)) return -2;
        if(disc==15&&qn>32) return -2;
        if(xw_u32(w,(uint32_t)disc,measure)) return -1;
        rc=xw_var(w,sx_tmp,qn,measure)?-1:0;
    } else if(strcmp(head,"vec")==0||strcmp(head,"map")==0){
        int ismap=head[0]=='m';
        if(xw_u32(w,ismap?17u:16u,measure)) return -1;
        if(xw_u32(w,1,measure)) return -1; // present
        // Count first would need a tree; write a placeholder length and
        // backpatch (emit pass), or count (measure pass).
        uint8_t *lenpos=NULL;
        if(measure) w->count+=4;
        else {
            if(w->p+4>w->end) return -1;
            lenpos=w->p; w->p+=4;
        }
        uint32_t cnt=0;
        for(;;){
            sx_ws(s);
            if(*s->p==')') break;
            if(ismap){
                rc=xe_val(s,w,measure); if(rc) return rc;
                rc=xe_val(s,w,measure); if(rc) return rc;
                cnt++;
            } else {
                rc=xe_val(s,w,measure); if(rc) return rc;
                cnt++;
            }
            if(cnt>0xFFFFFFFu) return -2;
        }
        if(!measure){
            lenpos[0]=(uint8_t)(cnt>>24); lenpos[1]=(uint8_t)(cnt>>16);
            lenpos[2]=(uint8_t)(cnt>>8); lenpos[3]=(uint8_t)cnt;
        }
        rc=0;
    } else if(strcmp(head,"vec-null")==0){
        if(xw_u32(w,16,measure)) return -1;
        rc=xw_u32(w,0,measure)?-1:0;
    } else if(strcmp(head,"map-null")==0){
        if(xw_u32(w,17,measure)) return -1;
        rc=xw_u32(w,0,measure)?-1:0;
    } else if(strcmp(head,"addr")==0){
        if(sx_atom(s,at,SX_CAP+1)) return -2;
        if(xw_u32(w,18,measure)) return -1;
        rc=xe_addr_atom(at,w,measure);
    } else if(strcmp(head,"contract-instance")==0){
        if(xw_u32(w,19,measure)) return -1;
        rc=xe_exec(s,w,measure); if(rc) return rc;
        // storage: (map ...) or (map-null), parsed as a val-less map.
        sx_ws(s);
        if(sx_open(s)) return -2;
        char mh[16];
        if(sx_atom(s,mh,sizeof(mh))) return -2;
        if(strcmp(mh,"map-null")==0){
            if(xw_u32(w,0,measure)) return -1;
            rc=sx_close(s);
        } else if(strcmp(mh,"map")==0){
            if(xw_u32(w,1,measure)) return -1;
            uint8_t *lenpos=NULL;
            if(measure) w->count+=4;
            else { if(w->p+4>w->end) return -1; lenpos=w->p; w->p+=4; }
            uint32_t cnt=0;
            for(;;){
                sx_ws(s);
                if(*s->p==')') break;
                rc=xe_val(s,w,measure); if(rc) return rc;
                rc=xe_val(s,w,measure); if(rc) return rc;
                cnt++;
                if(cnt>0xFFFFFFFu) return -2;
            }
            if(!measure){
                lenpos[0]=(uint8_t)(cnt>>24); lenpos[1]=(uint8_t)(cnt>>16);
                lenpos[2]=(uint8_t)(cnt>>8); lenpos[3]=(uint8_t)cnt;
            }
            rc=sx_close(s);
        } else return -2;
    } else if(strcmp(head,"ledger-key-instance")==0){
        rc=xw_u32(w,20,measure)?-1:0;
    } else if(strcmp(head,"ledger-key-nonce")==0){
        if(sx_atom(s,at,SX_CAP+1)) return -2;
        int64_t nv=0;
        if(sx_i64(at,&nv)) return -2;
        if(xw_u32(w,21,measure)) return -1;
        rc=xw_u64(w,(uint64_t)nv,measure)?-1:0;
    } else return -2;
    if(rc==0) rc=sx_close(s);
    return rc;
}

// ---- xdr decode ----
// Reader. Returns 0 ok, -2 bad xdr. emit=0 validates without printing.
typedef struct { const uint8_t *p, *end; int depth; } xr_t;
static int xr_bytes(xr_t *r, uint8_t *out, size_t n){
    if((size_t)(r->end-r->p)<n) return -2;
    if(out) memcpy(out,r->p,n);
    r->p+=n; return 0;
}
static int xr_u32(xr_t *r, uint32_t *v){
    uint8_t b[4];
    if(xr_bytes(r,b,4)) return -2;
    *v=((uint32_t)b[0]<<24)|((uint32_t)b[1]<<16)|((uint32_t)b[2]<<8)|b[3];
    return 0;
}
static int xr_u64(xr_t *r, uint64_t *v){
    uint8_t b[8];
    if(xr_bytes(r,b,8)) return -2;
    uint64_t x=0;
    for(int i=0;i<8;i++) x=(x<<8)|b[i];
    *v=x; return 0;
}
static int xr_fix(xr_t *r, uint8_t *out, size_t n){
    if(xr_bytes(r,out,n)) return -2;
    size_t pad=(4-n%4)%4;
    if((size_t)(r->end-r->p)<pad) return -2;
    r->p+=pad; return 0;
}
// Variable opaque: length prefix, then bytes. The bytes pointer is only
// valid until the next read on emit pass (sequential consumption).
static int xr_var(xr_t *r, const uint8_t **d, size_t *n){
    uint32_t len=0;
    if(xr_u32(r,&len)) return -2;
    size_t pad=(4-len%4)%4;
    if((size_t)(r->end-r->p)<(size_t)len+pad) return -2;
    *d=r->p; *n=len; r->p+=len+pad; return 0;
}

static void xd_open(xr_t *r, const char *head, int emit){
    (void)r;
    if(emit){ put('('); put_str(head); }
}
static void xd_sp(int emit){ if(emit) put(' '); }
static void xd_close(xr_t *r, int emit){ (void)r; if(emit) put(')'); }

static void put_u64_dec(uint64_t v){
    char t[24]; int m=0;
    if(v==0) t[m++]='0';
    else while(v){ t[m++]=(char)('0'+v%10); v/=10; }
    while(m) put(t[--m]);
}
static void put_escaped(const uint8_t *d, size_t n){
    static const char *hx="0123456789abcdef";
    put('"');
    for(size_t i=0;i<n;i++){
        uint8_t c=d[i];
        if(c=='"') put_str("\\\"");
        else if(c=='\\') put_str("\\\\");
        else if(c=='\n') put_str("\\n");
        else if(c=='\t') put_str("\\t");
        else if(c=='\r') put_str("\\r");
        else if(c>=0x20&&c<0x7F) put(c);
        else { put('\\'); put('x'); put(hx[c>>4]); put(hx[c&15]); }
    }
    put('"');
}

static int xd_val(xr_t *r, int emit); // fwd

static int xd_enter(xr_t *r){ // depth gate for every printed '('
    r->depth++;
    if(r->depth>XDR_DEPTH) return -2;
    return 0;
}
static void xd_leave(xr_t *r){ r->depth--; }

// Decode one SCAddress and print the bare strkey (emit) or skip it.
// strkey_enc prints a trailing newline, so decode renders addresses via
// a local buffer instead.
static int xd_addr(xr_t *r, int emit){
    uint32_t t=0;
    if(xr_u32(r,&t)) return -2;
    if(t>5) return -2;
    uint8_t ver, pay[40]; size_t plen=0;
    if(t==0){
        uint32_t kt=0;
        if(xr_u32(r,&kt)) return -2;
        if(kt!=0) return -2;
        if(xr_fix(r,pay,32)) return -2;
        ver=SK_G; plen=32;
    } else if(t==1||t==4){
        if(xr_fix(r,pay,32)) return -2;
        ver=t==1?SK_C:SK_L; plen=32;
    } else if(t==3){
        uint32_t vt=0;
        if(xr_u32(r,&vt)) return -2;
        if(vt!=0) return -2;
        pay[0]=0;
        if(xr_fix(r,pay+1,32)) return -2;
        ver=SK_B; plen=33;
    } else {
        uint64_t id=0;
        uint8_t k[32];
        if(xr_u64(r,&id)) return -2;
        if(xr_fix(r,k,32)) return -2;
        memcpy(pay,k,32);
        for(int i=0;i<8;i++) pay[32+i]=(uint8_t)(id>>(56-8*i));
        ver=t==2?SK_M:SK_W; plen=40;
    }
    if(emit){
        uint8_t body[1+40], full[1+40+2];
        body[0]=ver; memcpy(body+1,pay,plen);
        uint16_t crc=crc16_xmodem(body,1+plen);
        memcpy(full,body,1+plen);
        full[1+plen]=(uint8_t)(crc&0xFF); full[1+plen+1]=(uint8_t)(crc>>8);
        char txt[72]; size_t n=b32_enc(txt,full,1+plen+2);
        for(size_t i=0;i<n;i++) put(txt[i]);
    }
    return 0;
}

static int xd_exec(xr_t *r, int emit){
    if(xd_enter(r)) return -2;
    uint32_t t=0;
    if(xr_u32(r,&t)){ xd_leave(r); return -2; }
    int rc=-2;
    if(t==0){
        uint8_t h[32];
        if(xr_fix(r,h,32)){ xd_leave(r); return -2; }
        xd_open(r,"wasm",emit); xd_sp(emit);
        if(emit){ put('0'); put('x'); put_hex(h,32); }
        xd_close(r,emit); rc=0;
    } else if(t==1){
        xd_open(r,"stellar-asset",emit); xd_close(r,emit); rc=0;
    } else if(t==2){
        xd_open(r,"external-ref",emit); xd_sp(emit);
        rc=xd_addr(r,emit);
        if(rc==0){
            const uint8_t *d=NULL; size_t n=0;
            rc=xr_var(r,&d,&n);
            if(rc==0){ xd_sp(emit); if(emit) put_escaped(d,n); xd_close(r,emit); }
        }
    }
    xd_leave(r);
    return rc;
}

static int xd_map_body(xr_t *r, int emit){
    // Option flag (lenient: nonzero = present) + entries.
    uint32_t f=0;
    if(xr_u32(r,&f)) return -2;
    if(xd_enter(r)) return -2;
    int rc;
    if(!f){ xd_open(r,"map-null",emit); xd_close(r,emit); rc=0; }
    else {
        uint32_t len=0;
        if(xr_u32(r,&len)){ xd_leave(r); return -2; }
        xd_open(r,"map",emit);
        rc=0;
        for(uint32_t i=0;i<len;i++){
            xd_sp(emit); rc=xd_val(r,emit); if(rc) break;
            xd_sp(emit); rc=xd_val(r,emit); if(rc) break;
        }
        if(rc==0) xd_close(r,emit);
    }
    xd_leave(r);
    return rc;
}

static int xd_val(xr_t *r, int emit){
    uint32_t t=0;
    if(xr_u32(r,&t)) return -2;
    if(t==17) return xd_map_body(r,emit); // enters itself, exactly once
    if(t>22) return -2;
    if(xd_enter(r)) return -2;
    int rc=-2;
    uint32_t u=0; uint64_t q=0;
    const uint8_t *d=NULL; size_t n=0;
    uint8_t h[32];
    switch(t){
    case 0:
        if(xr_u32(r,&u)){ break; }
        xd_open(r,"bool",emit); xd_sp(emit);
        if(emit) put_str(u?"true":"false");
        xd_close(r,emit); rc=0; break;
    case 1:
        xd_open(r,"void",emit); xd_close(r,emit); rc=0; break;
    case 2: {
        uint32_t et=0, code=0;
        if(xr_u32(r,&et)||et>9) break;
        if(xr_u32(r,&code)) break;
        if(et!=0&&code>9) break; // SDK validates SCErrorCode
        xd_open(r,"error",emit); xd_sp(emit);
        if(emit) put_str(ERR_NAMES[et]);
        xd_sp(emit); if(emit) put_u64_dec(code);
        xd_close(r,emit); rc=0; break;
    }
    case 3: case 4: {
        int sg=t==4;
        if(xr_u32(r,&u)) break;
        xd_open(r,sg?"i32":"u32",emit); xd_sp(emit);
        if(emit){
            if(sg&&(u&0x80000000u)){ put('-'); put_u64_dec(0u-u); }
            else put_u64_dec(u);
        }
        xd_close(r,emit); rc=0; break;
    }
    case 5: case 6: case 7: case 8: {
        int sg=t==6;
        if(xr_u64(r,&q)) break;
        xd_open(r,t==5?"u64":t==6?"i64":t==7?"time":"dur",emit); xd_sp(emit);
        if(emit){
            if(sg&&(q>>63)){ put('-'); put_u64_dec(0uLL-q); }
            else put_u64_dec(q);
        }
        xd_close(r,emit); rc=0; break;
    }
    case 9: case 10: {
        int sg=t==10;
        uint8_t b[16];
        if(xr_bytes(r,b,16)) break;
        u128_t v;
        for(int i=0;i<4;i++)
            v.d[i]=((uint32_t)b[12-4*i]<<24)|((uint32_t)b[13-4*i]<<16)|
                   ((uint32_t)b[14-4*i]<<8)|b[15-4*i];
        xd_open(r,sg?"i128":"u128",emit); xd_sp(emit);
        if(emit){
            if(sg&&(v.d[3]&0x80000000u)){
                u128_t z,m; u128_zero(&z); u128_sub_borrow(&m,&z,&v);
                char dec[64]; u128_to_dec(&m,dec);
                put('-'); put_str(dec);
            } else { char dec[64]; u128_to_dec(&v,dec); put_str(dec); }
        }
        xd_close(r,emit); rc=0; break;
    }
    case 11: case 12:
        if(xr_fix(r,h,32)) break;
        xd_open(r,t==11?"u256":"i256",emit); xd_sp(emit);
        if(emit){ put('0'); put('x'); put_hex(h,32); }
        xd_close(r,emit); rc=0; break;
    case 13:
        if(xr_var(r,&d,&n)) break;
        xd_open(r,"bytes",emit); xd_sp(emit);
        if(emit){ put('0'); put('x'); put_hex(d,n); }
        xd_close(r,emit); rc=0; break;
    case 14: case 15: case 22:
        if(xr_var(r,&d,&n)) break;
        if(t==15&&n>32) break; // SDK enforces SCSYMBOL_LIMIT on decode
        xd_open(r,t==14?"string":t==15?"symbol":"executable-tag",emit); xd_sp(emit);
        if(emit) put_escaped(d,n);
        xd_close(r,emit); rc=0; break;
    case 16: {
        uint32_t f=0;
        if(xr_u32(r,&f)) break;
        if(!f){ xd_open(r,"vec-null",emit); xd_close(r,emit); rc=0; break; }
        uint32_t len=0;
        if(xr_u32(r,&len)) break;
        xd_open(r,"vec",emit); rc=0;
        for(uint32_t i=0;i<len;i++){ xd_sp(emit); rc=xd_val(r,emit); if(rc) break; }
        if(rc==0) xd_close(r,emit);
        break;
    }
    case 18:
        xd_open(r,"addr",emit); xd_sp(emit);
        rc=xd_addr(r,emit);
        if(rc==0) xd_close(r,emit);
        break;
    case 19:
        xd_open(r,"contract-instance",emit); xd_sp(emit);
        rc=xd_exec(r,emit);
        if(rc==0){ xd_sp(emit); rc=xd_map_body(r,emit); }
        if(rc==0) xd_close(r,emit);
        break;
    case 20:
        xd_open(r,"ledger-key-instance",emit); xd_close(r,emit); rc=0; break;
    case 21:
        if(xr_u64(r,&q)) break;
        xd_open(r,"ledger-key-nonce",emit); xd_sp(emit);
        if(emit){ if(q>>63){ put('-'); put_u64_dec(0uLL-q); } else put_u64_dec(q); }
        xd_close(r,emit); rc=0; break;
    default: break;
    }
    xd_leave(r);
    return rc;
}

// ---- xdr entry ----
static int xe_asset(sx_t *s, xw_t *w, int measure){
    if(sx_open(s)) return -2;
    char head[16];
    if(sx_atom(s,head,sizeof(head))) return -2;
    int rc=-2;
    if(strcmp(head,"native")==0){
        rc=xw_u32(w,0,measure)?-1:0;
    } else if(strcmp(head,"credit4")==0||strcmp(head,"credit12")==0){
        int is12=strcmp(head,"credit12")==0;
        size_t maxc=is12?12u:4u;
        char *code=(char*)sx_tmp;
        if(sx_atom(s,code,SX_CAP+1)) return -2;
        size_t cl=strlen(code);
        if(cl<1||cl>maxc) return -2;
        for(size_t i=0;i<cl;i++){
            char c=code[i];
            if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9'))) return -2;
        }
        if(xw_u32(w,is12?2u:1u,measure)) return -1;
        uint8_t cb[12]; memset(cb,0,sizeof(cb)); memcpy(cb,code,cl);
        if(xw_data(w,cb,is12?12u:4u,measure)) return -1;
        char *iss=(char*)sx_tmp;
        if(sx_atom(s,iss,SX_CAP+1)) return -2;
        if(iss[0]!='G') return -2; // issuers are ed25519 accounts
        uint8_t k[32];
        if(strkey_dec(SK_G,k,iss)<0) return -2;
        if(xw_u32(w,0,measure)) return -1;
        rc=xw_data(w,k,32,measure)?-1:0;
    }
    if(rc==0) rc=sx_close(s);
    return rc;
}

static int xe_preimage(sx_t *s, xw_t *w, int measure){
    if(sx_open(s)) return -2;
    char head[16];
    if(sx_atom(s,head,sizeof(head))) return -2;
    int rc=-2;
    if(strcmp(head,"from-addr")==0){
        char *ad=(char*)sx_tmp;
        if(sx_atom(s,ad,SX_CAP+1)) return -2;

        size_t adn=strlen(ad)+1;
        if(adn>sizeof(ADSAVE_1)) return -2;
        memcpy(ADSAVE_1,ad,adn);
        char *hx=(char*)sx_tmp;
        if(sx_atom(s,hx,SX_CAP+1)) return -2;
        uint8_t salt[32];
        if(parse_hex_bytes(salt,sizeof(salt),hx)!=32) return -2;
        if(xw_u32(w,0,measure)) return -1;
        rc=xe_addr_atom(ADSAVE_1,w,measure);
        if(rc==0) rc=xw_data(w,salt,32,measure)?-1:0;
    } else if(strcmp(head,"from-asset")==0){
        if(xw_u32(w,1,measure)) return -1;
        rc=xe_asset(s,w,measure);
    }
    if(rc==0) rc=sx_close(s);
    return rc;
}

static int xe_inv(sx_t *s, xw_t *w, int measure); // fwd

static int xe_fn(sx_t *s, xw_t *w, int measure){
    if(sx_open(s)) return -2;
    char head[24];
    if(sx_atom(s,head,sizeof(head))) return -2;
    int rc=-2;
    if(strcmp(head,"contract-fn")==0){
        char *ad=(char*)sx_tmp;
        if(sx_atom(s,ad,SX_CAP+1)) return -2;

        size_t adn=strlen(ad)+1;
        if(adn>sizeof(ADSAVE_2)) return -2;
        memcpy(ADSAVE_2,ad,adn);
        size_t fnn=0;
        if(sx_quoted(s,sx_tmp,SX_CAP,&fnn)) return -2;
        if(fnn>32) return -2;

        memcpy(fnsave,sx_tmp,fnn);
        // (args v...): wrapper list, children are vals.
        if(sx_open(s)) return -2;
        char ah[8];
        if(sx_atom(s,ah,sizeof(ah))) return -2;
        if(strcmp(ah,"args")!=0) return -2;
        if(xw_u32(w,0,measure)) return -1;
        rc=xe_addr_atom(ADSAVE_2,w,measure);
        if(rc) return rc;
        if(xw_var(w,fnsave,fnn,measure)) return -1;
        uint8_t *lenpos=NULL;
        if(measure) w->count+=4;
        else { if(w->p+4>w->end) return -1; lenpos=w->p; w->p+=4; }
        uint32_t cnt=0;
        for(;;){
            sx_ws(s);
            if(*s->p==')') break;
            rc=xe_val(s,w,measure); if(rc) return rc;
            cnt++;
            if(cnt>0xFFFFFFFu) return -2;
        }
        if(!measure){
            lenpos[0]=(uint8_t)(cnt>>24); lenpos[1]=(uint8_t)(cnt>>16);
            lenpos[2]=(uint8_t)(cnt>>8); lenpos[3]=(uint8_t)cnt;
        }
        rc=sx_close(s);
    } else if(strcmp(head,"create-contract")==0||strcmp(head,"create-contract-v2")==0){
        int isv2=strcmp(head,"create-contract-v2")==0;
        if(xw_u32(w,isv2?2u:1u,measure)) return -1;
        rc=xe_preimage(s,w,measure); if(rc) return rc;
        rc=xe_exec(s,w,measure); if(rc) return rc;
        if(isv2){
            if(sx_open(s)) return -2;
            char ah[16];
            if(sx_atom(s,ah,sizeof(ah))) return -2;
            if(strcmp(ah,"ctor-args")!=0) return -2;
            uint8_t *lenpos=NULL;
            if(measure) w->count+=4;
            else { if(w->p+4>w->end) return -1; lenpos=w->p; w->p+=4; }
            uint32_t cnt=0;
            for(;;){
                sx_ws(s);
                if(*s->p==')') break;
                rc=xe_val(s,w,measure); if(rc) return rc;
                cnt++;
                if(cnt>0xFFFFFFFu) return -2;
            }
            if(!measure){
                lenpos[0]=(uint8_t)(cnt>>24); lenpos[1]=(uint8_t)(cnt>>16);
                lenpos[2]=(uint8_t)(cnt>>8); lenpos[3]=(uint8_t)cnt;
            }
            rc=sx_close(s);
        }
    }
    if(rc==0) rc=sx_close(s);
    return rc;
}

static int xe_inv(sx_t *s, xw_t *w, int measure){
    if(sx_open(s)) return -2;
    char head[8];
    if(sx_atom(s,head,sizeof(head))) return -2;
    if(strcmp(head,"invoke")!=0) return -2;
    int rc=xe_fn(s,w,measure); if(rc) return rc;
    if(sx_open(s)) return -2;
    char sh[8];
    if(sx_atom(s,sh,sizeof(sh))) return -2;
    if(strcmp(sh,"subs")!=0) return -2;
    uint8_t *lenpos=NULL;
    if(measure) w->count+=4;
    else { if(w->p+4>w->end) return -1; lenpos=w->p; w->p+=4; }
    uint32_t cnt=0;
    for(;;){
        sx_ws(s);
        if(*s->p==')') break;
        rc=xe_inv(s,w,measure); if(rc) return rc;
        cnt++;
        if(cnt>0xFFFFFFFu) return -2;
    }
    if(!measure){
        lenpos[0]=(uint8_t)(cnt>>24); lenpos[1]=(uint8_t)(cnt>>16);
        lenpos[2]=(uint8_t)(cnt>>8); lenpos[3]=(uint8_t)cnt;
    }
    rc=sx_close(s);
    if(rc==0) rc=sx_close(s);
    return rc;
}

// (cred-addr ...) as a bare struct (no discriminant); the top-level
// creds and delegates wrappers add it. allow_v2 accepts the -v2 head
// (same struct; top level only — the delegates inner is v1-shaped).
static int xe_addrcreds_body(sx_t *s, xw_t *w, int measure, int allow_v2){
    if(sx_open(s)) return -2;
    char head[16];
    if(sx_atom(s,head,sizeof(head))) return -2;
    if(strcmp(head,"cred-addr")!=0&&
       !(allow_v2&&strcmp(head,"cred-addr-v2")==0)) return -2;
    char *ad=(char*)sx_tmp;
    if(sx_atom(s,ad,SX_CAP+1)) return -2;

    size_t adn=strlen(ad)+1;
    if(adn>sizeof(ADSAVE_3)) return -2;
    memcpy(ADSAVE_3,ad,adn);
    char *no=(char*)sx_tmp;
    if(sx_atom(s,no,SX_CAP+1)) return -2;
    int64_t nonce=0;
    if(sx_i64(no,&nonce)) return -2;
    char *ex=(char*)sx_tmp;
    if(sx_atom(s,ex,SX_CAP+1)) return -2;
    uint64_t exp=0;
    if(sx_u64lim(ex,0xFFFFFFFFULL,&exp)) return -2;
    int rc=xe_addr_atom(ADSAVE_3,w,measure); if(rc) return rc;
    if(xw_u64(w,(uint64_t)nonce,measure)) return -1;
    if(xw_u32(w,(uint32_t)exp,measure)) return -1;
    rc=xe_val(s,w,measure); if(rc) return rc;
    return sx_close(s);
}

static int xe_delegate(sx_t *s, xw_t *w, int measure){
    if(sx_open(s)) return -2;
    char head[16];
    if(sx_atom(s,head,sizeof(head))) return -2;
    if(strcmp(head,"delegate")!=0) return -2;
    char *ad=(char*)sx_tmp;
    if(sx_atom(s,ad,SX_CAP+1)) return -2;

    size_t adn=strlen(ad)+1;
    if(adn>sizeof(ADSAVE_4)) return -2;
    memcpy(ADSAVE_4,ad,adn);
    // Signature val next would clobber ad: consume the address first.
    // (Save/restore around the val: vals can nest arbitrarily.)
    int rc=xe_addr_atom(ADSAVE_4,w,measure); if(rc) return rc;
    rc=xe_val(s,w,measure); if(rc) return rc;
    if(sx_open(s)) return -2;
    char nh[16];
    if(sx_atom(s,nh,sizeof(nh))) return -2;
    if(strcmp(nh,"nested")!=0) return -2;
    uint8_t *lenpos=NULL;
    if(measure) w->count+=4;
    else { if(w->p+4>w->end) return -1; lenpos=w->p; w->p+=4; }
    uint32_t cnt=0;
    for(;;){
        sx_ws(s);
        if(*s->p==')') break;
        rc=xe_delegate(s,w,measure); if(rc) return rc;
        cnt++;
        if(cnt>0xFFFFFFFu) return -2;
    }
    if(!measure){
        lenpos[0]=(uint8_t)(cnt>>24); lenpos[1]=(uint8_t)(cnt>>16);
        lenpos[2]=(uint8_t)(cnt>>8); lenpos[3]=(uint8_t)cnt;
    }
    rc=sx_close(s);
    if(rc==0) rc=sx_close(s);
    return rc;
}

static int xe_creds(sx_t *s, xw_t *w, int measure){
    // Peek the head: cred-src/cred-addr(-v2) carry their discriminant,
    // cred-delegates wraps a bare addrcreds struct.
    sx_ws(s);
    const char *save=s->p;
    if(sx_open(s)) return -2;
    char head[24];
    if(sx_atom(s,head,sizeof(head))) return -2;
    s->p=save; s->depth--; // rewind; the body re-consumes
    if(strcmp(head,"cred-src")==0){
        if(sx_open(s)) return -2;
        if(sx_atom(s,head,sizeof(head))) return -2;
        if(xw_u32(w,0,measure)) return -1;
        return sx_close(s);
    }
    if(strcmp(head,"cred-addr")==0||strcmp(head,"cred-addr-v2")==0){
        if(xw_u32(w,strcmp(head,"cred-addr-v2")==0?2u:1u,measure)) return -1;
        return xe_addrcreds_body(s,w,measure,1);
    }
    if(strcmp(head,"cred-delegates")==0){
        if(sx_open(s)) return -2;
        if(sx_atom(s,head,sizeof(head))) return -2;
        if(xw_u32(w,3,measure)) return -1;
        int rc=xe_addrcreds_body(s,w,measure,0); if(rc) return rc;
        if(sx_open(s)) return -2;
        char dh[16];
        if(sx_atom(s,dh,sizeof(dh))) return -2;
        if(strcmp(dh,"delegates")!=0) return -2;
        uint8_t *lenpos=NULL;
        if(measure) w->count+=4;
        else { if(w->p+4>w->end) return -1; lenpos=w->p; w->p+=4; }
        uint32_t cnt=0;
        for(;;){
            sx_ws(s);
            if(*s->p==')') break;
            rc=xe_delegate(s,w,measure); if(rc) return rc;
            cnt++;
            if(cnt>0xFFFFFFFu) return -2;
        }
        if(!measure){
            lenpos[0]=(uint8_t)(cnt>>24); lenpos[1]=(uint8_t)(cnt>>16);
            lenpos[2]=(uint8_t)(cnt>>8); lenpos[3]=(uint8_t)cnt;
        }
        rc=sx_close(s);
        if(rc==0) rc=sx_close(s);
        return rc;
    }
    return -2;
}

static int xe_entry(sx_t *s, xw_t *w, int measure){
    if(sx_open(s)) return -2;
    char head[8];
    if(sx_atom(s,head,sizeof(head))) return -2;
    if(strcmp(head,"entry")!=0) return -2;
    int rc=xe_creds(s,w,measure); if(rc) return rc;
    rc=xe_inv(s,w,measure); if(rc) return rc;
    return sx_close(s);
}

static int xd_asset(xr_t *r, int emit){
    if(xd_enter(r)) return -2;
    uint32_t t=0;
    if(xr_u32(r,&t)){ xd_leave(r); return -2; }
    int rc=-2;
    if(t==0){
        xd_open(r,"native",emit); xd_close(r,emit); rc=0;
    } else if(t==1||t==2){
        size_t nb=t==1?4u:12u;
        uint8_t cb[12];
        if(xr_fix(r,cb,nb)){ xd_leave(r); return -2; }
        size_t cl=nb;
        while(cl>0&&cb[cl-1]==0) cl--;
        if(cl<1){ xd_leave(r); return -2; }
        for(size_t i=0;i<cl;i++){
            char c=(char)cb[i];
            if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9'))){
                xd_leave(r); return -2;
            }
        }
        uint32_t kt=0;
        if(xr_u32(r,&kt)){ xd_leave(r); return -2; }
        if(kt!=0){ xd_leave(r); return -2; }
        uint8_t k[32];
        if(xr_fix(r,k,32)){ xd_leave(r); return -2; }
        xd_open(r,t==1?"credit4":"credit12",emit); xd_sp(emit);
        if(emit) for(size_t i=0;i<cl;i++) put(cb[i]);
        xd_sp(emit);
        if(emit){
            uint8_t body[1+32], full[1+32+2];
            body[0]=SK_G; memcpy(body+1,k,32);
            uint16_t crc=crc16_xmodem(body,33);
            memcpy(full,body,33);
            full[33]=(uint8_t)(crc&0xFF); full[34]=(uint8_t)(crc>>8);
            char txt[72]; size_t n=b32_enc(txt,full,35);
            for(size_t i=0;i<n;i++) put(txt[i]);
        }
        xd_close(r,emit); rc=0;
    }
    xd_leave(r);
    return rc;
}

static int xd_preimage(xr_t *r, int emit){
    if(xd_enter(r)) return -2;
    uint32_t t=0;
    if(xr_u32(r,&t)){ xd_leave(r); return -2; }
    int rc=-2;
    if(t==0){
        xd_open(r,"from-addr",emit); xd_sp(emit);
        rc=xd_addr(r,emit);
        if(rc==0){
            uint8_t salt[32];
            rc=xr_fix(r,salt,32);
            if(rc==0){ xd_sp(emit); if(emit){ put('0'); put('x'); put_hex(salt,32); } xd_close(r,emit); }
        }
    } else if(t==1){
        xd_open(r,"from-asset",emit); xd_sp(emit);
        rc=xd_asset(r,emit);
        if(rc==0) xd_close(r,emit);
    }
    xd_leave(r);
    return rc;
}

static int xd_inv(xr_t *r, int emit); // fwd

static int xd_fn(xr_t *r, int emit){
    if(xd_enter(r)) return -2;
    uint32_t t=0;
    if(xr_u32(r,&t)){ xd_leave(r); return -2; }
    int rc=-2;
    if(t==0){
        xd_open(r,"contract-fn",emit); xd_sp(emit);
        rc=xd_addr(r,emit);
        if(rc==0){
            const uint8_t *d=NULL; size_t n=0;
            rc=xr_var(r,&d,&n);
            if(rc==0&&n>32) rc=-2;
            if(rc==0){
                xd_sp(emit); if(emit) put_escaped(d,n);
                uint32_t len=0;
                rc=xr_u32(r,&len);
                if(rc==0){
                    xd_sp(emit);
                    if(xd_enter(r)) rc=-2;
                    else {
                        xd_open(r,"args",emit); rc=0;
                        for(uint32_t i=0;i<len;i++){ xd_sp(emit); rc=xd_val(r,emit); if(rc) break; }
                        if(rc==0) xd_close(r,emit);
                        xd_leave(r);
                    }
                }
                if(rc==0) xd_close(r,emit);
            }
        }
    } else if(t==1||t==2){
        xd_open(r,t==1?"create-contract":"create-contract-v2",emit); xd_sp(emit);
        rc=xd_preimage(r,emit);
        if(rc==0){ xd_sp(emit); rc=xd_exec(r,emit); }
        if(rc==0&&t==2){
            uint32_t len=0;
            rc=xr_u32(r,&len);
            if(rc==0){
                xd_sp(emit);
                if(xd_enter(r)) rc=-2;
                else {
                    xd_open(r,"ctor-args",emit); rc=0;
                    for(uint32_t i=0;i<len;i++){ xd_sp(emit); rc=xd_val(r,emit); if(rc) break; }
                    if(rc==0) xd_close(r,emit);
                    xd_leave(r);
                }
            }
        }
        if(rc==0) xd_close(r,emit);
    }
    xd_leave(r);
    return rc;
}

static int xd_inv(xr_t *r, int emit){
    if(xd_enter(r)) return -2;
    xd_open(r,"invoke",emit); xd_sp(emit);
    int rc=xd_fn(r,emit);
    if(rc==0){
        uint32_t len=0;
        rc=xr_u32(r,&len);
        if(rc==0){
            xd_sp(emit);
            if(xd_enter(r)) rc=-2;
            else {
                xd_open(r,"subs",emit); rc=0;
                for(uint32_t i=0;i<len;i++){ xd_sp(emit); rc=xd_inv(r,emit); if(rc) break; }
                if(rc==0) xd_close(r,emit);
                xd_leave(r);
            }
        }
    }
    if(rc==0) xd_close(r,emit);
    xd_leave(r);
    return rc;
}

static int xd_addrcreds_body(xr_t *r, int emit, int v2){
    if(xd_enter(r)) return -2;
    xd_open(r,v2?"cred-addr-v2":"cred-addr",emit); xd_sp(emit);
    int rc=xd_addr(r,emit);
    uint64_t nonce=0; uint32_t exp=0;
    if(rc==0) rc=xr_u64(r,&nonce);
    if(rc==0) rc=xr_u32(r,&exp);
    if(rc==0){
        xd_sp(emit);
        if(emit){ if(nonce>>63){ put('-'); put_u64_dec(0uLL-nonce); } else put_u64_dec(nonce); }
        xd_sp(emit); if(emit) put_u64_dec(exp);
        xd_sp(emit); rc=xd_val(r,emit);
    }
    if(rc==0) xd_close(r,emit);
    xd_leave(r);
    return rc;
}

static int xd_delegate(xr_t *r, int emit){
    if(xd_enter(r)) return -2;
    xd_open(r,"delegate",emit); xd_sp(emit);
    int rc=xd_addr(r,emit);
    if(rc==0){ xd_sp(emit); rc=xd_val(r,emit); }
    if(rc==0){
        uint32_t len=0;
        rc=xr_u32(r,&len);
        if(rc==0){
            xd_sp(emit);
            if(xd_enter(r)) rc=-2;
            else {
                xd_open(r,"nested",emit); rc=0;
                for(uint32_t i=0;i<len;i++){ xd_sp(emit); rc=xd_delegate(r,emit); if(rc) break; }
                if(rc==0) xd_close(r,emit);
                xd_leave(r);
            }
        }
    }
    if(rc==0) xd_close(r,emit);
    xd_leave(r);
    return rc;
}

static int xd_creds(xr_t *r, int emit){
    uint32_t t=0;
    if(xr_u32(r,&t)) return -2;
    if(t==1||t==2) return xd_addrcreds_body(r,emit,t==2); // enters once
    if(t>3) return -2;
    if(xd_enter(r)) return -2;
    int rc=-2;
    if(t==0){
        xd_open(r,"cred-src",emit); xd_close(r,emit); rc=0;
    } else {
        xd_open(r,"cred-delegates",emit); xd_sp(emit);
        rc=xd_addrcreds_body(r,emit,0);
        if(rc==0){
            uint32_t len=0;
            rc=xr_u32(r,&len);
            if(rc==0){
                xd_sp(emit);
                if(xd_enter(r)) rc=-2;
                else {
                    xd_open(r,"delegates",emit); rc=0;
                    for(uint32_t i=0;i<len;i++){ xd_sp(emit); rc=xd_delegate(r,emit); if(rc) break; }
                    if(rc==0) xd_close(r,emit);
                    xd_leave(r);
                }
            }
        }
        if(rc==0) xd_close(r,emit);
    }
    xd_leave(r);
    return rc;
}

static int xd_entry(xr_t *r, int emit){
    if(xd_enter(r)) return -2;
    xd_open(r,"entry",emit); xd_sp(emit);
    int rc=xd_creds(r,emit);
    if(rc==0){ xd_sp(emit); rc=xd_inv(r,emit); }
    if(rc==0) xd_close(r,emit);
    xd_leave(r);
    return rc;
}

static void handle_xdr(char *arg){
    // No tmp copy: tokenize in place (arg points into line, which is
    // scratch) to keep the frame small for the recursion below.
    char *p=arg;
    while(isspace((unsigned char)*p)) p++;
    char *op=p;
    while(*p && !isspace((unsigned char)*p)) p++;
    if(*p) *p++=0;
    while(isspace((unsigned char)*p)) p++;
    char *ty=p;
    while(*p && !isspace((unsigned char)*p)) p++;
    if(*p) *p++=0;
    while(isspace((unsigned char)*p)) p++;
    char *rest=p;
    if(!*op||!*ty){
        // "xdr" / "xdr enc" (missing words) vs unknown words.
        if(!*op) { put_str("error (no input)\n"); return; }
        if(strcmp(op,"enc")!=0&&strcmp(op,"dec")!=0){ put_str("error (bad op)\n"); return; }
        put_str("error (no input)\n"); return;
    }
    int isenc=strcmp(op,"enc")==0, isdec=strcmp(op,"dec")==0;
    int isval=strcmp(ty,"val")==0, isentry=strcmp(ty,"entry")==0;
    if((!isenc&&!isdec)||(!isval&&!isentry)){ put_str("error (bad op)\n"); return; }
    if(!*rest){ put_str("error (no input)\n"); return; }
    if(isenc){
        const char *sx=rest;
        if(sx[0]=='@'){
            char *e=rest+1;
            while(*e && !isspace((unsigned char)*e)) e++;
            char save=*e; *e=0;
            const char *f=file_arg(rest);
            *e=save;
            if(!f){ put_str("error (no file)\n"); return; }
            char *t=e;
            while(isspace((unsigned char)*t)) t++;
            if(*t){ put_str("error (bad op)\n"); return; }
            sx=f;
        }
        size_t slen=strlen(sx);
        if(slen>SX_CAP){ put_str("error (too long)\n"); return; }
        memcpy(sx_buf,sx,slen+1);
        xw_t w; w.p=xdr_out; w.end=xdr_out+XDR_CAP; w.count=0;
        sx_t s1; s1.p=sx_buf; s1.depth=0;
        int rc=isval?xe_val(&s1,&w,1):xe_entry(&s1,&w,1);
        if(rc==-2){ put_str("error (bad val)\n"); return; }
        if(rc!=0){ put_str("error (too long)\n"); return; }
        sx_ws(&s1);
        if(*s1.p){ put_str("error (bad val)\n"); return; }
        if(w.count>XDR_CAP){ put_str("error (too long)\n"); return; }
        sx_t s2; s2.p=sx_buf; s2.depth=0;
        w.p=xdr_out; w.count=0;
        rc=isval?xe_val(&s2,&w,0):xe_entry(&s2,&w,0);
        if(rc!=0){ put_str("error (too long)\n"); return; } // unreachable
        put('0'); put('x'); put_hex(xdr_out,(size_t)(w.p-xdr_out)); put('\n');
        return;
    }
    // dec: single hex/@file token, nothing after.
    char *e=rest;
    while(*e && !isspace((unsigned char)*e)) e++;
    char *t=e;
    while(isspace((unsigned char)*t)) t++;
    if(*t){ put_str("error (bad op)\n"); return; }
    *e=0;
    int isf=0; const char *hx=resolve_tok(rest,&isf);
    if(!hx){ put_str("error (no file)\n"); return; }

    int n=parse_hex_bytes(xb,sizeof(xb),hx);
    // Over-cap hex also lands here: @file content tops out at 2046
    // bytes and sol_in far below, so (bad hex) covers every decode
    // input uniformly; there is no decode (too long).
    if(n<0){ put_str("error (bad hex)\n"); return; }
    xr_t r1; r1.p=xb; r1.end=xb+n; r1.depth=0;
    int drc=isval?xd_val(&r1,0):xd_entry(&r1,0);
    if(drc!=0||r1.p!=r1.end){ put_str("error (bad xdr)\n"); return; }
    xr_t r2; r2.p=xb; r2.end=xb+n; r2.depth=0;
    drc=isval?xd_val(&r2,1):xd_entry(&r2,1);
    if(drc!=0){ put_str("error (bad xdr)\n"); return; } // unreachable
    put('\n');
}

// ---- authhash ----
// The 32-byte Soroban signature payload: SHA-256 over the HashIdPreimage
// (Stellar-transaction.x: type 9 = networkID, nonce, exp, invocation;
// type 10 adds the address before the invocation). Legacy ADDRESS creds
// hash type 9; V2/delegates hash type 10 bound to the TOP-LEVEL address
// (CAP-71; delegates never enter the preimage).
typedef struct { int v2; uint8_t addr[64]; size_t addrlen; int64_t nonce; uint32_t exp; } ah_t;

// End pointer just past the balanced form at *p=='('. Quote-aware
// (backslash escapes the next char), mirroring _sexpr_end; NULL when
// unbalanced. Splits only — the entry parser validates.
static const char *ah_scan(const char *p){
    int depth=0, instr=0;
    for(;;){
        char c=*p;
        if(!c) return NULL;
        if(instr){
            if(c=='\\'){ p++; if(!*p) return NULL; p++; continue; }
            if(c=='"') instr=0;
            p++; continue;
        }
        if(c=='"') instr=1;
        else if(c=='(') depth++;
        else if(c==')'){ depth--; if(depth==0) return p+1; }
        p++;
    }
}

// Skip one balanced form over validated input (NUL is a defensive -2).
static int sx_skip_form(sx_t *s){
    sx_ws(s);
    if(*s->p!='(') return -2;
    const char *e=ah_scan(s->p);
    if(!e) return -2;
    s->p=e;
    return 0;
}

static int ah_addrcreds(sx_t *s, ah_t *ah, int allow_v2){
    if(sx_open(s)) return -2;
    char head[16];
    if(sx_atom(s,head,sizeof(head))) return -2;
    if(strcmp(head,"cred-addr")!=0&&
       !(allow_v2&&strcmp(head,"cred-addr-v2")==0)) return -2;
    ah->v2=(strcmp(head,"cred-addr-v2")==0);
    char *ad=(char*)sx_tmp;
    if(sx_atom(s,ad,SX_CAP+1)) return -2;

    size_t adn=strlen(ad)+1;
    if(adn>sizeof(ah_adsave)) return -2;
    memcpy(ah_adsave,ad,adn);
    char *no=(char*)sx_tmp;
    if(sx_atom(s,no,SX_CAP+1)) return -2;
    if(sx_i64(no,&ah->nonce)) return -2;
    char *ex=(char*)sx_tmp;
    if(sx_atom(s,ex,SX_CAP+1)) return -2;
    uint64_t exp=0;
    if(sx_u64lim(ex,0xFFFFFFFFULL,&exp)) return -2;
    ah->exp=(uint32_t)exp;
    xw_t aw; aw.p=ah->addr; aw.end=ah->addr+sizeof(ah->addr); aw.count=0;
    int rc=xe_addr_atom(ah_adsave,&aw,0); if(rc) return rc;
    ah->addrlen=(size_t)(aw.p-ah->addr);
    uint32_t disc=((uint32_t)ah->addr[0]<<24)|((uint32_t)ah->addr[1]<<16)|
        ((uint32_t)ah->addr[2]<<8)|ah->addr[3];
    if(disc>1) return -2; // the SDK authorizes G/C addresses only
    if(sx_skip_form(s)) return -2; // signature: validated, not hashed
    return sx_close(s);
}

static int ah_creds(sx_t *s, ah_t *ah){
    sx_ws(s);
    const char *save=s->p;
    if(sx_open(s)) return -2;
    char head[24];
    if(sx_atom(s,head,sizeof(head))) return -2;
    s->p=save; s->depth--;
    if(strcmp(head,"cred-src")==0) return -2; // valid entry, no payload
    if(strcmp(head,"cred-addr")==0||strcmp(head,"cred-addr-v2")==0)
        return ah_addrcreds(s,ah,1);
    if(strcmp(head,"cred-delegates")==0){
        if(sx_open(s)) return -2;
        if(sx_atom(s,head,sizeof(head))) return -2;
        int rc=ah_addrcreds(s,ah,0); if(rc) return rc;
        ah->v2=1;
        if(sx_skip_form(s)) return -2; // delegates: validated, not hashed
        return sx_close(s);
    }
    return -2;
}

static void handle_authhash(char *arg){
    char *p=arg;
    while(isspace((unsigned char)*p)) p++;
    if(!*p){ put_str("error (no input)\n"); return; }
    const char *sx; size_t slen; char *rest;
    if(*p=='@'){
        char *e=p;
        while(*e && !isspace((unsigned char)*e)) e++;
        char save=*e; *e=0;
        const char *f=file_arg(p);
        *e=save;
        if(!f){ put_str("error (no file)\n"); return; }
        sx=f; slen=strlen(f); rest=e;
    } else {
        if(*p!='('){ put_str("error (bad val)\n"); return; }
        const char *end=ah_scan(p);
        if(!end){ put_str("error (bad val)\n"); return; }
        sx=p; slen=(size_t)(end-p); rest=(char*)end;
    }
    while(isspace((unsigned char)*rest)) rest++;
    char *pp=rest, *ppe=rest+strlen(rest);
    while(ppe>pp && isspace((unsigned char)ppe[-1])) ppe--;
    if(pp==ppe){ put_str("error (no input)\n"); return; }
    const uint8_t *ppb; size_t pplen;
    int single=1;
    for(char *t=pp;t<ppe;t++) if(isspace((unsigned char)*t)){ single=0; break; }
    if(pp[0]=='@'&&single){
        char save=*ppe; *ppe=0;
        const char *f=file_arg(pp);
        *ppe=save;
        if(!f){ put_str("error (no file)\n"); return; }
        const char *q=f;
        while(isspace((unsigned char)*q)) q++;
        const char *qe=q+strlen(q);
        while(qe>q && isspace((unsigned char)qe[-1])) qe--;
        ppb=(const uint8_t*)q; pplen=(size_t)(qe-q);
    } else { ppb=(const uint8_t*)pp; pplen=(size_t)(ppe-pp); }
    if(slen>SX_CAP){ put_str("error (too long)\n"); return; }
    memcpy(sx_buf,sx,slen); sx_buf[slen]=0;
    // Walk 1: the entry validates exactly as `xdr enc entry` (same code),
    // so authhash accepts exactly the entries xdr enc accepts.
    xw_t w; w.p=xdr_out; w.end=xdr_out+XDR_CAP; w.count=0;
    sx_t s1; s1.p=sx_buf; s1.depth=0;
    int rc=xe_entry(&s1,&w,1);
    if(rc==-2){ put_str("error (bad val)\n"); return; }
    if(rc!=0){ put_str("error (too long)\n"); return; }
    sx_ws(&s1);
    if(*s1.p){ put_str("error (bad val)\n"); return; }
    // Walk 2: extract the hashed fields, emit the invocation.
    static ah_t ah;
    sx_t s2; s2.p=sx_buf; s2.depth=0;
    char eh[8];
    if(sx_open(&s2)||sx_atom(&s2,eh,sizeof(eh))||strcmp(eh,"entry")!=0){
        put_str("error (bad val)\n"); return; } // unreachable
    rc=ah_creds(&s2,&ah);
    if(rc==-2){ put_str("error (bad val)\n"); return; }
    if(rc!=0){ put_str("error (too long)\n"); return; } // unreachable
    w.p=xdr_out; w.count=0;
    rc=xe_inv(&s2,&w,0);
    if(rc==-2){ put_str("error (bad val)\n"); return; } // unreachable
    if(rc!=0){ put_str("error (too long)\n"); return; }
    if(sx_close(&s2)){ put_str("error (bad val)\n"); return; } // unreachable
    size_t invlen=(size_t)(w.p-xdr_out);
    // network_id = sha256(passphrase), then the preimage stream.
    static SHA256_CTX nctx, hctx;

    sha256_init(&nctx); sha256_update(&nctx,ppb,pplen); sha256_final(&nctx,netid);
    sha256_init(&hctx);
    uint8_t be[8];
    uint32_t env=ah.v2?10u:9u;
    be[0]=(uint8_t)(env>>24); be[1]=(uint8_t)(env>>16);
    be[2]=(uint8_t)(env>>8); be[3]=(uint8_t)env;
    sha256_update(&hctx,be,4);
    sha256_update(&hctx,netid,32);
    uint64_t nn=(uint64_t)ah.nonce;
    for(int i=0;i<8;i++) be[i]=(uint8_t)(nn>>(56-8*i));
    sha256_update(&hctx,be,8);
    be[0]=(uint8_t)(ah.exp>>24); be[1]=(uint8_t)(ah.exp>>16);
    be[2]=(uint8_t)(ah.exp>>8); be[3]=(uint8_t)ah.exp;
    sha256_update(&hctx,be,4);
    if(ah.v2) sha256_update(&hctx,ah.addr,ah.addrlen);
    sha256_update(&hctx,xdr_out,invlen);
    sha256_final(&hctx,st_digest);
    put('0'); put('x'); put_hex(st_digest,32); put('\n');
}

// ---- qr ----
// qr <text|@file>: byte mode, EC level M, versions 1-10, smallest fit,
// mask by ISO penalty (ties -> lowest). All tables transcribed from
// segno 1.6.6 (BSD; our oracle): consts (capacities, ECC, format,
// version, alignment) and encoder.py (bitstream incl. its pad quirk,
// placement, masks, penalty). Verified bit for bit against
// segno.make(..., error='m', version=V, mode='byte').
static const uint16_t QR_CAP[10]={14,26,42,62,84,106,122,152,180,213};
typedef struct { uint8_t nb, tot, dat; } qr_ec_t;
static const qr_ec_t QR_ECC[10][2]={
    {{1,26,16},{0,0,0}},{{1,44,28},{0,0,0}},{{1,70,44},{0,0,0}},
    {{2,50,32},{0,0,0}},{{2,67,43},{0,0,0}},{{4,43,27},{0,0,0}},
    {{4,49,31},{0,0,0}},{{2,60,38},{2,61,39}},{{3,58,36},{2,59,37}},
    {{4,69,43},{1,70,44}}};
static const uint16_t QR_NDATA[10]={16,28,44,64,86,108,124,154,182,216};
static const uint16_t QR_NTOT[10]={26,44,70,100,134,172,196,242,292,346};
static const uint8_t QR_REM[10]={0,7,7,7,7,7,0,0,0,0};
static const uint16_t QR_FMT[8]={0x5412,0x5125,0x5e7c,0x5b4b,0x45f9,0x40ce,0x4f97,0x4aa0};
static const uint32_t QR_VINFO[4]={0x07c94,0x085bc,0x09a99,0x0a4d3};
static const uint8_t QR_ALIGN[10][4]={{0,0,0,0},
    {2,6,18,0},{2,6,22,0},{2,6,26,0},{2,6,30,0},{2,6,34,0},
    {3,6,22,38},{3,6,24,42},{3,6,26,46},{3,6,28,50}};
// RS generator polys, log form (segno GEN_POLY), by ec words.
static const uint8_t QR_G10[10]={251,67,46,61,118,70,64,94,32,45};
static const uint8_t QR_G16[16]={120,104,107,109,102,161,76,3,91,191,147,169,182,194,225,120};
static const uint8_t QR_G18[18]={215,234,158,94,184,97,118,170,79,187,152,148,252,179,5,98,96,153};
static const uint8_t QR_G22[22]={210,171,247,242,93,230,14,109,221,53,200,74,8,172,98,80,219,134,160,105,165,231};
static const uint8_t QR_G24[24]={229,121,135,48,211,117,251,126,159,180,169,152,192,226,228,218,111,0,117,232,87,96,227,21};
static const uint8_t QR_G26[26]={173,125,158,2,103,182,118,17,145,201,111,28,165,53,161,21,245,142,13,102,48,227,153,145,218,70};
static const uint8_t *const QR_GENP[10]={QR_G10,QR_G16,QR_G26,QR_G18,QR_G24,QR_G16,QR_G18,QR_G22,QR_G22,QR_G26};
static const uint8_t QR_ECW[10]={10,16,26,18,24,16,18,22,22,26};

#define QR_MAXB ((57*57+7)/8) // 407: V10 modules, packed bits





static int qr_gf_init=0;

static int qr_gbit(const uint8_t *a, int i){ return (a[i>>3]>>(i&7))&1; }
static void qr_sbit(uint8_t *a, int i, int v){
    if(v) a[i>>3]|=(uint8_t)(1<<(i&7));
    else a[i>>3]&=~(uint8_t)(1<<(i&7));
}
#define QR_M(sz,r,c) qr_gbit(qr_mod,(r)*(sz)+(c))
#define QR_MS(sz,r,c,v) qr_sbit(qr_mod,(r)*(sz)+(c),v)
#define QR_F(sz,r,c) qr_gbit(qr_func,(r)*(sz)+(c))
#define QR_FS(sz,r,c) qr_sbit(qr_func,(r)*(sz)+(c),1)

static void qr_gf(void){
    if(qr_gf_init) return;
    qr_gf_init=1;
    qr_gexp[0]=1;
    for(int i=1;i<512;i++){
        int x=qr_gexp[i-1]<<1;
        if(x&0x100) x^=0x11D;
        qr_gexp[i]=(uint8_t)x;
    }
    for(int i=0;i<255;i++) qr_glog[qr_gexp[i]]=(uint8_t)i;
    qr_glog[0]=0;
}

// Bit writer over qr_cw (MSB first). Bits beyond NDATA*8 (the pad
// quirk's overflow byte) are written then ignored by blocking.
typedef struct { int n; } qr_bw_t;
static void qr_put(qr_bw_t *w, uint32_t v, int len){
    for(int i=len-1;i>=0;i--){
        if(w->n>>3 < (int)sizeof(qr_cw) && (v>>i)&1)
            qr_cw[w->n>>3]|=(uint8_t)(1<<(7-(w->n&7)));
        w->n++;
    }
}

static void qr_data(const uint8_t *d, size_t n, int vi){
    int capb=(int)QR_NDATA[vi]*8;
    memset(qr_cw,0,sizeof(qr_cw));
    qr_bw_t w; w.n=0;
    qr_put(&w,0x4,4); // byte mode
    qr_put(&w,(uint32_t)n,vi==9?16:8);
    for(size_t i=0;i<n;i++) qr_put(&w,d[i],8);
    int rem=capb-w.n;
    qr_put(&w,0,rem<4?rem:4); // terminator
    qr_put(&w,0,8-(w.n&7)); // pad to byte; segno adds 8 when aligned
    int ncw=w.n/8, nd=(int)QR_NDATA[vi];
    for(int i=ncw;i<nd;i++) qr_cw[i]=(uint8_t)(((i-ncw)&1)?0x11:0xEC);
}

static void qr_rs_block(const uint8_t *data, int ndata,
                        const uint8_t *gen, int nec){
    // EC bytes land in qr_tmp[ndata..ndata+nec).
    for(int i=0;i<ndata;i++) qr_tmp[i]=data[i];
    for(int i=0;i<nec;i++) qr_tmp[ndata+i]=0;
    for(int k=0;k<ndata;k++){
        uint8_t c=qr_tmp[k];
        if(c){
            int lc=qr_glog[c];
            for(int x=0;x<nec;x++)
                qr_tmp[k+1+x]^=qr_gexp[lc+gen[x]];
        }
    }
}

static void qr_final(int vi){
    memset(qr_fin,0,sizeof(qr_fin)); // tail reads as remainder zeros
    int nb1=QR_ECC[vi][0].nb, d1=QR_ECC[vi][0].dat;
    int nb2=QR_ECC[vi][1].nb, d2=QR_ECC[vi][1].dat;
    int nb=nb1+nb2, nec=(int)QR_ECW[vi], nd=(int)QR_NDATA[vi];
    // Data interleave (zip_longest over blocks).
    int p=0, maxd=d1>d2?d1:d2;
    for(int j=0;j<maxd;j++) for(int b=0;b<nb;b++){
        int dat=b<nb1?d1:d2;
        if(j>=dat) continue;
        int off=b<nb1?b*d1+j:nb1*d1+(b-nb1)*d2+j;
        qr_fin[p++]=qr_cw[off];
    }
    // EC per block, scattered straight into final positions (byte j
    // of every block); no stash, so no self-overlap at any version.
    for(int b=0;b<nb;b++){
        int dat=b<nb1?d1:d2;
        int off=b<nb1?b*d1:nb1*d1+(b-nb1)*d2;
        qr_rs_block(qr_cw+off,dat,QR_GENP[vi],nec);
        for(int j=0;j<nec;j++) qr_fin[nd+j*nb+b]=qr_tmp[dat+j];
    }
}

static const uint8_t QR_FIND[9][9]={
    {0,0,0,0,0,0,0,0,0},{0,1,1,1,1,1,1,1,0},{0,1,0,0,0,0,0,1,0},
    {0,1,0,1,1,1,0,1,0},{0,1,0,1,1,1,0,1,0},{0,1,0,1,1,1,0,1,0},
    {0,1,0,0,0,0,0,1,0},{0,1,1,1,1,1,1,1,0},{0,0,0,0,0,0,0,0,0}};
static const uint8_t QR_ALN[5][5]={
    {1,1,1,1,1},{1,0,0,0,1},{1,0,1,0,1},{1,0,0,0,1},{1,1,1,1,1}};

static void qr_build(int vi, int size){
    memset(qr_mod,0,QR_MAXB); memset(qr_func,0,QR_MAXB);
    // Reserve format + version areas (function; read as 0 until set).
    for(int i=0;i<9;i++){ QR_FS(size,i,8); QR_FS(size,8,i); }
    for(int i=1;i<9;i++){ QR_FS(size,size-i,8); QR_FS(size,8,size-i); }
    if(vi>=6) for(int i=0;i<6;i++){
        QR_FS(size,i,size-11); QR_FS(size,i,size-10); QR_FS(size,i,size-9);
        QR_FS(size,size-11,i); QR_FS(size,size-10,i); QR_FS(size,size-9,i);
    }
    // Timing row 6 / col 6.
    int bit=1;
    for(int i=8;i<size-8;i++){
        QR_MS(size,i,6,bit); QR_FS(size,i,6);
        QR_MS(size,6,i,bit); QR_FS(size,6,i);
        bit^=1;
    }
    // Finders with separators (segno's 9x9 slices).
    const int ci[3]={0,0,size-8}, cj[3]={0,size-8,0};
    const int off[3]={1,1,0}, sep[3]={1,0,1};
    for(int k=0;k<3;k++) for(int r=0;r<8;r++) for(int c=0;c<8;c++){
        QR_MS(size,ci[k]+r,cj[k]+c,QR_FIND[off[k]+r][sep[k]+c]);
        QR_FS(size,ci[k]+r,cj[k]+c);
    }
    // Alignment patterns (skip the three finder overlaps).
    if(vi>=1){
        int np=QR_ALIGN[vi][0], mn=QR_ALIGN[vi][1], mx=QR_ALIGN[vi][np];
        for(int a=1;a<=np;a++) for(int b=1;b<=np;b++){
            int x=QR_ALIGN[vi][a], y=QR_ALIGN[vi][b];
            if((x==mn&&y==mn)||(x==mn&&y==mx)||(x==mx&&y==mn)) continue;
            for(int r=0;r<5;r++) for(int c=0;c<5;c++){
                QR_MS(size,x-2+r,y-2+c,QR_ALN[r][c]);
                QR_FS(size,x-2+r,y-2+c);
            }
        }
    }
}

static int qr_bit_at(int k, int nbits){
    if(k>=nbits) return 0;
    return (qr_fin[k>>3]>>(7-(k&7)))&1;
}

static void qr_place(int size, int nbits){
    int idx=0;
    for(int right=size-1;right>0;right-=2){
        int r=right; if(r<=6) r--;
        for(int v=0;v<size;v++) for(int z=0;z<2;z++){
            int j=r-z;
            int up=(((r)&2)==0); up^=(j<6);
            int i=up?size-1-v:v;
            if(!QR_F(size,i,j)&&idx<nbits){ QR_MS(size,i,j,qr_bit_at(idx,nbits)); idx++; }
        }
    }
}

static int qr_maskfn(int m, int i, int j){
    switch(m){
    case 0: return ((i+j)&1)==0;
    case 1: return (i&1)==0;
    case 2: return j%3==0;
    case 3: return (i+j)%3==0;
    case 4: return ((i/2+j/3)&1)==0;
    case 5: { int t=i*j; return (t&1)+(t%3)==0; }
    case 6: { int t=i*j; return (((t&1)+(t%3))&1)==0; }
    default: return ((((i+j)&1)+(i*j)%3)&1)==0;
    }
}

static void qr_applymask(int size, int m){
    for(int i=0;i<size;i++) for(int j=0;j<size;j++)
        if(!QR_F(size,i,j)&&qr_maskfn(m,i,j))
            QR_MS(size,i,j,QR_M(size,i,j)^1);
}

// N3 finder-like runs in row (col=-1) or column idx. Mirrors segno's
// rescan (count at idx+7, skip at idx+4).
static int qr_n3line(int size, int idx, int col){
    static const uint8_t pat[7]={1,0,1,1,1,0,1};
    int count=0, at=0;
    for(;;){
        int f=-1;
        for(int k=at;k+7<=size;k++){
            int ok=1;
            for(int t=0;t<7;t++){
                int b=col?QR_M(size,k+t,idx):QR_M(size,idx,k+t);
                if(b!=pat[t]){ ok=0; break; }
            }
            if(ok){ f=k; break; }
        }
        if(f<0) return count;
        int off=f+7, surrounded=1;
        if(f!=0&&f!=size-7){
            int pre=1, post=1, a=f-4<0?0:f-4, e=off+4>size?size:off+4;
            for(int k=a;k<f;k++){
                int b=col?QR_M(size,k,idx):QR_M(size,idx,k);
                if(b){ pre=0; break; }
            }
            for(int k=off;k<e;k++){
                int b=col?QR_M(size,k,idx):QR_M(size,idx,k);
                if(b){ post=0; break; }
            }
            surrounded=pre||post;
        }
        if(surrounded){ count+=40; at=off; }
        else at=f+4;
    }
}

static int qr_penalty(int size){
    int n1=0, n2=0, n3=0, dark=0;
    for(int i=0;i<size;i++){
        int rprev=-1, cprev=-1, rc=0, cc=0;
        for(int j=0;j<size;j++){
            int rb=QR_M(size,i,j), cb=QR_M(size,j,i);
            dark+=rb;
            if(rb==rprev) rc++; else { if(rc>=5) n1+=rc-2; rc=1; }
            if(cb==cprev) cc++; else { if(cc>=5) n1+=cc-2; cc=1; }
            if(i>0&&j>0&&rb==rprev&&rb==QR_M(size,i-1,j)&&rb==QR_M(size,i-1,j-1))
                n2+=3;
            rprev=rb; cprev=cb;
        }
        n3+=qr_n3line(size,i,0)+qr_n3line(size,i,1);
        if(rc>=5) n1+=rc-2;
        if(cc>=5) n1+=cc-2;
    }
    // N4 in doubles, mirroring segno's operation order exactly.
    double pct=(double)dark/(double)(size*size);
    double v=pct*100.0-50.0;
    if(v<0) v=-v;
    int n4=10*(int)(v/5.0);
    return n1+n2+n3+n4;
}

static void qr_format(int size, int mask, int vi){
    uint16_t fmt=QR_FMT[mask];
    int voff=0, hoff=0;
    for(int i=0;i<8;i++){
        int vb=(fmt>>i)&1, hb=(fmt>>(14-i))&1;
        if(i==6){ voff=1; hoff=1; }
        QR_MS(size,i+voff,8,vb);
        QR_MS(size,8,i+hoff,hb);
        QR_MS(size,8,size-1-i,vb);
        QR_MS(size,size-1-i,8,hb);
    }
    QR_MS(size,size-8,8,1); // dark module
    if(vi>=6){
        uint32_t vn=QR_VINFO[vi-6];
        for(int i=0;i<6;i++){
            int b1=(vn>>(i*3))&1, b2=(vn>>(i*3+1))&1, b3=(vn>>(i*3+2))&1;
            QR_MS(size,size-11,i,b1); QR_MS(size,size-10,i,b2); QR_MS(size,size-9,i,b3);
            QR_MS(size,i,size-11,b1); QR_MS(size,i,size-10,b2); QR_MS(size,i,size-9,b3);
        }
    }
}

static void qr_print(int ver, int size){
    put_str("qr v");
    if(ver>=10) put((int)('0'+ver/10));
    put((int)('0'+ver%10));
    put(' ');
    put((int)('0'+size/10));
    put((int)('0'+size%10));
    put('\n');
    for(int i=0;i<size;i++){
        for(int j=0;j<size;j++) put(QR_M(size,i,j)?'1':'0');
        put('\n');
    }
}

static void handle_qr(char *arg){
    char *p=arg;
    while(isspace((unsigned char)*p)) p++;
    if(!*p){ put_str("error (no input)\n"); return; }
    const uint8_t *txt; size_t len;
    if(*p=='@'){
        char *e=p;
        while(*e && !isspace((unsigned char)*e)) e++;
        char *t=e;
        while(isspace((unsigned char)*t)) t++;
        if(*t){ put_str("error (bad op)\n"); return; }
        char save=*e; *e=0;
        const char *f=file_arg(p);
        *e=save;
        if(!f){ put_str("error (no file)\n"); return; }
        const char *q=f;
        while(isspace((unsigned char)*q)) q++;
        const char *qe=q+strlen(q);
        while(qe>q && isspace((unsigned char)qe[-1])) qe--;
        txt=(const uint8_t*)q; len=(size_t)(qe-q);
    } else {
        char *qe=p+strlen(p);
        while(qe>p && isspace((unsigned char)qe[-1])) qe--;
        txt=(const uint8_t*)p; len=(size_t)(qe-p);
    }
    if(len==0){ put_str("error (no input)\n"); return; }
    if(len>QR_CAP[9]){ put_str("error (too long)\n"); return; }
    int vi=0;
    while(len>QR_CAP[vi]) vi++;
    int size=17+4*(vi+1);
    qr_gf();
    qr_data(txt,len,vi);
    qr_final(vi);
    qr_build(vi,size);
    qr_place(size,(int)QR_NTOT[vi]*8+(int)QR_REM[vi]);
    int best=0, bestscore=0x7FFFFFFF;
    for(int m=0;m<8;m++){
        qr_applymask(size,m);
        int s=qr_penalty(size);
        if(s<bestscore){ bestscore=s; best=m; }
        qr_applymask(size,m);
    }
    qr_applymask(size,best);
    qr_format(size,best,vi);
    qr_print(vi+1,size);
}

// ---- help / dispatch ----
static void handle_help(const char *arg){
    (void)arg;
    put_str(
"strkey enc <G|C> <hex32>\n"
"strkey enc M <hex32> <id-u64>\n"
"strkey dec <G...|C...|M...>\n"
"amount <decimal> <decimals> (SEP-41 i128; 7 = classic)\n"
"unamount <int> <decimals>\n"
"xdr enc val <sexpr|@file>\n"
"xdr dec val <hex|@file>\n"
"xdr enc entry <sexpr|@file>\n"
"xdr dec entry <hex|@file>\n"
"authhash <sexpr|@file> <passphrase>\n"
"qr <text|@file>\n"
"help\n");
}

static int is_subcmd(const char *w){
    return strcmp(w,"strkey")==0||strcmp(w,"amount")==0||strcmp(w,"unamount")==0
        ||strcmp(w,"xdr")==0||strcmp(w,"authhash")==0||strcmp(w,"qr")==0||strcmp(w,"help")==0;
}

void handle_stellar_cmd(const char *cmd){
    // Static: the stack is 4 KB and the xdr codec recurses (each level
    // ~176 B); a 2 KB auto line plus tmp buffers plus recursion would
    // overflow it. Single-threaded firmware: reuse is safe.
    cpy_cap(st_line, cmd, sizeof(st_line));
    char *p=st_line;
    while(isspace((unsigned char)*p)) p++;
    char *head=p;
    while(*p && !isspace((unsigned char)*p)) p++;
    if(*p){ *p++=0; }
    char *arg=p;
    if(strcmp(head,"stellar")==0){
        char *q=arg;
        while(isspace((unsigned char)*q)) q++;
        char *w=q;
        while(*q && !isspace((unsigned char)*q)) q++;
        char saved=*q; *q=0;
        if(is_subcmd(w)){ head=w; arg=q+1; }
        else { *q=saved; }
    }
    if(strcmp(head,"strkey")==0) handle_strkey(arg);
    else if(strcmp(head,"amount")==0) handle_amount(arg);
    else if(strcmp(head,"unamount")==0) handle_unamount(arg);
    else if(strcmp(head,"xdr")==0) handle_xdr(arg);
    else if(strcmp(head,"authhash")==0) handle_authhash(arg);
    else if(strcmp(head,"qr")==0) handle_qr(arg);
    else if(strcmp(head,"help")==0) handle_help(arg);
    else { put_str("error (unknown cmd)\n"); }
}

#undef st_line
#undef raw
#undef xdr_out
#undef sx_buf
#undef sx_tmp
#undef bb
#undef fnsave
#undef xb
#undef ah_adsave
#undef netid
#undef st_digest
#undef qr_mod
#undef qr_func
#undef qr_gexp
#undef qr_glog
#undef qr_cw
#undef qr_fin
#undef qr_tmp
#undef stkey_tmp
#undef ADSAVE_0
#undef ADSAVE_1
#undef ADSAVE_2
#undef ADSAVE_3
#undef ADSAVE_4
// Pins: the union members above must keep the lane's exact sizes.
_Static_assert(sizeof(((stellar_scratch_t*)0)->line) == 2048, "stellar line");
_Static_assert(sizeof(((stellar_scratch_t*)0)->raw) == 2600, "stellar raw");
_Static_assert(sizeof(((stellar_scratch_t*)0)->xdr_out) == XDR_CAP, "stellar xdr_out");
_Static_assert(sizeof(((stellar_scratch_t*)0)->sx_buf) == SX_CAP+1, "stellar sx_buf");
_Static_assert(sizeof(((stellar_scratch_t*)0)->sx_tmp) == SX_CAP+1, "stellar sx_tmp");
_Static_assert(sizeof(((stellar_scratch_t*)0)->bb) == 2048, "stellar bb");
_Static_assert(sizeof(((stellar_scratch_t*)0)->xb) == 2048, "stellar xb");
_Static_assert(sizeof(((stellar_scratch_t*)0)->qr_mod) == QR_MAXB, "stellar qr_mod");
_Static_assert(sizeof(((stellar_scratch_t*)0)->qr_cw) == 346, "stellar qr_cw");
_Static_assert(sizeof(((stellar_scratch_t*)0)->qr_tmp) == 70, "stellar qr_tmp");
_Static_assert(sizeof(((stellar_scratch_t*)0)->stkey_tmp) == 2048, "stellar stkey_tmp");
