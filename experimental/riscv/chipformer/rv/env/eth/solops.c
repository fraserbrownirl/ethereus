// sol ops for the all-chains image, from sol-demo sol.c @9791e2b.
// Entry: handle_sol_cmd(sub-line) — the lane handle_cmd renamed; eth.c
// strips the `sol ` prefix first. Shared code (u128/sha256/b58/borsh, put,
// hex_nibble, file_arg, cpy_cap) comes from the eth image exactly once.
// Static buffers live in combi_scratch.sol (nops.h); handlers exclusive.
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include "rt.h"
#include "util.h"
#include "u128.h"
#include "b58.h"
#include "conte/sha256.h"
#include "names.h"
#include "curve_mono.h"
#include "borsh.h"
#include "nops.h"

// Union members (nops.h sol_scratch_t); sizeof/& keep working.
#define sha_data (combi_scratch.sol.sha_data)
#define b58_bin (combi_scratch.sol.b58_bin)
#define b58_txt (combi_scratch.sol.b58_txt)
#define pda_buf (combi_scratch.sol.pda_buf)
#define borsh_bin (combi_scratch.sol.borsh_bin)
#define borsh_txt (combi_scratch.sol.borsh_txt)
#define borsh_filetxt (combi_scratch.sol.borsh_filetxt)
#define ix_ids (combi_scratch.sol.ix_ids)
#define memotxt (combi_scratch.sol.memotxt)
#define sol_line (combi_scratch.sol.sol_line)
#define htmp (combi_scratch.sol.htmp)

// ---- sha256 ----

static void handle_sha256(const char *arg){
    char *tmp = htmp; cpy_cap(tmp, arg, sizeof(htmp));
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

// ---- b58 ----
// Binary cap: 256 bytes (4x a signature; pubkeys/hashes are 32). The
// conversion is quadratic, so 1024 bytes would cost ~15M trace tokens
// against ~60k command budgets. Longer inputs are error (too long).
#define B58_MAX_BIN 256


static void handle_b58(const char *arg){
    char *tmp = htmp; cpy_cap(tmp, arg, sizeof(htmp));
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

// ---- u64 / u128 ----
// Expression grammar: + - * / % ** ( ), non-negative decimal or 0x-hex
// literals, -(...) desugars to 0-(...). Overflow is always an error (no '!'
// suffix like eth). Matches Python's precedence (** right-assoc highest,
// then * / %, then + -) so the oracle can parse with ast.
static int prec_of(const char *op){
    if(strcmp(op,"**")==0) return 6;
    if(strcmp(op,"*")==0||strcmp(op,"/")==0||strcmp(op,"%")==0) return 5;
    if(strcmp(op,"+")==0||strcmp(op,"-")==0) return 4;
    return -1;
}
static int is_right_assoc(const char *op){ return strcmp(op,"**")==0; }

static int u64_dec_fits(const char *s){
    while(isspace((unsigned char)*s)) s++;
    if(*s=='-'||*s=='+') s++;
    while(*s=='0') s++;
    size_t n=0; const char *p=s;
    while(isdigit((unsigned char)*p)){ n++; p++; }
    if(n==0) return 1;
    if(n>20) return 0;
    if(n<20) return 1;
    return strncmp(s, "18446744073709551615", 20) <= 0;
}

static void handle_uint(const char *arg, int bits){
    char tmp[512]; cpy_cap(tmp, arg, sizeof(tmp));
    char *s=tmp; while(isspace((unsigned char)*s)) s++;
    char *e=s+strlen(s); while(e>s && isspace((unsigned char)e[-1])){ e--; *e=0; }
    int print_hex=0;
    char *str=s;
    size_t slen=strlen(str);
    // Trailing 'hex' word (0x output). It must be a separate word so hex
    // digits like "0x..he.." never strip.
    for(;;){
        while(slen>0 && isspace((unsigned char)str[slen-1])){ str[--slen]=0; }
        if(slen>3 && strncmp(str+slen-3,"hex",3)==0 && isspace((unsigned char)str[slen-4])){ print_hex=1; slen-=3; str[slen]=0; continue; }
        break;
    }

#define MAX_TOK 64
    struct Tok { int kind; //0 num,1 op,2 paren
        u128_t num;
        char op[3];
    } toks[MAX_TOK];
    int ntok=0;
    // Unary -(E)/+(E) before a paren group desugars to a WRAPPED (0-(E)):
    // bare "0-E" would mis-group after a binary operator ("5--(3)" must
    // error on the negative middle, not compute (5-0)-3). wrap_depth
    // records the depth inside each wrapped group; its own ')' earns an
    // extra synthetic ')'. (eth's bare desugar has this bug; sol fixes it.)
    int pdepth=0, wrap_pending=0;
    int wrap_depth[MAX_TOK]; int wrap_n=0;
#define PUSHOK(n) do{ if(ntok+(n)>MAX_TOK){ put_str("error (too complex)\n"); return; } }while(0)
    char *p=str;
    int expect_operand=1;
    while(*p){
        while(isspace((unsigned char)*p)) p++;
        if(!*p) break;
        if(expect_operand){
            if(*p=='('){
                PUSHOK(1);
                toks[ntok].kind=2; toks[ntok].op[0]='('; toks[ntok].op[1]=0; ntok++;
                pdepth++;
                if(wrap_pending){ wrap_depth[wrap_n++]=pdepth; wrap_pending=0; }
                p++; expect_operand=1; continue;
            }
            if(*p=='-' || *p=='+'){
                char *np=p+1; while(isspace((unsigned char)*np)) np++;
                if(*np=='('){
                    PUSHOK(3);
                    toks[ntok].kind=2; toks[ntok].op[0]='('; toks[ntok].op[1]=0; ntok++;
                    pdepth++; wrap_pending=1;
                    u128_t z; u128_zero(&z);
                    toks[ntok].kind=0; toks[ntok].num=z; ntok++;
                    toks[ntok].kind=1; toks[ntok].op[0]=*p; toks[ntok].op[1]=0; ntok++; p++; expect_operand=1; continue;
                }
            }
            char *start=p;
            int ishex=(p[0]=='0' && (p[1]=='x'||p[1]=='X'));
            if(ishex){
                p+=2;
                while(isxdigit((unsigned char)*p)) p++;
            } else {
                while(isdigit((unsigned char)*p)) p++;
            }
            size_t nlen=p-start;
            if(nlen==0){ put_str("error (parse)\n"); return; }
            if(nlen>=128){ put_str(ishex?"error (bad hex)\n":"error (bad dec)\n"); return; }
            char numbuf[128]; memcpy(numbuf,start,nlen); numbuf[nlen]=0;
            u128_t v;
            if(ishex){
                if(u128_parse_hex(&v,numbuf)!=0){ put_str("error (bad hex)\n"); return; }
                if(bits==64 && !u128_fits_u64(&v)){ put_str("error (bad hex)\n"); return; }
            } else {
                if(bits==64){
                    if(!u64_dec_fits(numbuf) || u128_parse_dec(&v,numbuf)!=0){ put_str("error (bad dec)\n"); return; }
                } else {
                    if(!u128_dec_fits(numbuf) || u128_parse_dec(&v,numbuf)!=0){ put_str("error (bad dec)\n"); return; }
                }
            }
            toks[ntok].kind=0; toks[ntok].num=v; ntok++;
            expect_operand=0;
        } else {
            if(*p==')'){
                PUSHOK(2);
                toks[ntok].kind=2; toks[ntok].op[0]=')'; toks[ntok].op[1]=0; ntok++;
                pdepth--;
                if(wrap_n>0 && wrap_depth[wrap_n-1]==pdepth+1){
                    toks[ntok].kind=2; toks[ntok].op[0]=')'; toks[ntok].op[1]=0; ntok++;
                    pdepth--; wrap_n--;
                }
                p++; expect_operand=0; continue;
            }
            if(p[0]=='*' && p[1]=='*'){ PUSHOK(1); toks[ntok].kind=1; toks[ntok].op[0]='*'; toks[ntok].op[1]='*'; toks[ntok].op[2]=0; ntok++; p+=2; expect_operand=1; continue; }
            if(strchr("+-*/%", *p)){ PUSHOK(1); toks[ntok].kind=1; toks[ntok].op[0]=*p; toks[ntok].op[1]=0; ntok++; p++; expect_operand=1; continue; }
            put_str("error (bad op)\n"); return;
        }
        if(ntok>=MAX_TOK){ put_str("error (too complex)\n"); return; }
    }
#undef PUSHOK
    if(ntok==0){ put_str("error (parse)\n"); return; }
    struct Tok output[MAX_TOK]; int out_n=0;
    struct Tok opstack[MAX_TOK]; int op_n=0;
    for(int i=0;i<ntok;i++){
        if(toks[i].kind==0){ output[out_n++]=toks[i]; }
        else if(toks[i].kind==2){
            if(toks[i].op[0]=='('){ opstack[op_n++]=toks[i]; }
            else {
                while(op_n>0 && opstack[op_n-1].op[0]!='('){ output[out_n++]=opstack[--op_n]; }
                if(op_n==0){ put_str("error (mismatch)\n"); return; }
                op_n--;
            }
        } else {
            while(op_n>0 && opstack[op_n-1].kind==1){
                int p1=prec_of(toks[i].op), p2=prec_of(opstack[op_n-1].op);
                if( (is_right_assoc(toks[i].op) && p1 < p2) || (!is_right_assoc(toks[i].op) && p1 <= p2) ){
                    output[out_n++]=opstack[--op_n];
                } else break;
            }
            opstack[op_n++]=toks[i];
        }
    }
    while(op_n>0){ if(opstack[op_n-1].op[0]=='('){ put_str("error (mismatch)\n"); return; } output[out_n++]=opstack[--op_n]; }
    u128_t stack[64]; int sp=-1;
    for(int i=0;i<out_n;i++){
        if(output[i].kind==0){ stack[++sp]=output[i].num; }
        else {
            if(sp<1){ put_str("error (stack)\n"); return; }
            u128_t b=stack[sp--], a=stack[sp--], r;
            const char *op=output[i].op;
            if(strcmp(op,"+")==0){
                if(u128_add_carry(&r,&a,&b)){ put_str("error (overflow)\n"); return; }
                if(bits==64 && !u128_fits_u64(&r)){ put_str("error (overflow)\n"); return; }
            } else if(strcmp(op,"-")==0){
                if(u128_sub_borrow(&r,&a,&b)){ put_str("error (underflow)\n"); return; }
            } else if(strcmp(op,"*")==0){
                u256prod_t pr; u128_mul_full(&pr,&a,&b);
                if(!u256prod_high_is_zero(&pr)){ put_str("error (overflow)\n"); return; }
                for(int k=0;k<4;k++) r.d[k]=pr.d[k];
                if(bits==64 && !u128_fits_u64(&r)){ put_str("error (overflow)\n"); return; }
            } else if(strcmp(op,"/")==0){
                if(u128_is_zero(&b)){ put_str("error (div by zero)\n"); return; }
                u128_t q, rem; u128_divmod(&q,&rem,&a,&b); r=q;
            } else if(strcmp(op,"%")==0){
                if(u128_is_zero(&b)){ put_str("error (div by zero)\n"); return; }
                u128_t q, rem; u128_divmod(&q,&rem,&a,&b); r=rem;
            } else if(strcmp(op,"**")==0){
                // 0/1 fast paths: 1**huge must not loop exp times.
                if(u128_is_zero(&a)){ u128_t e1; u128_one(&e1); r=u128_is_zero(&b)?e1:a; }
                else {
                    u128_t one; u128_one(&one);
                    if(u128_cmp(&a,&one)==0){ u128_one(&r); }
                    else {
                        u128_t res, cur_base=a, cur_exp=b;
                        u128_one(&res);
                        while(!u128_is_zero(&cur_exp)){
                            if(cur_exp.d[0]&1){
                                u256prod_t pr2; u128_mul_full(&pr2,&res,&cur_base);
                                if(!u256prod_high_is_zero(&pr2)){ put_str("error (overflow)\n"); return; }
                                for(int k=0;k<4;k++) res.d[k]=pr2.d[k];
                                if(bits==64 && !u128_fits_u64(&res)){ put_str("error (overflow)\n"); return; }
                            }
                            u256prod_t pr3; u128_mul_full(&pr3,&cur_base,&cur_base);
                            // The square overflows the bound: only harmless if
                            // no more multiplications will use it.
                            u128_t shifted=cur_exp; { uint32_t c=0; for(int k=3;k>=0;k--){ uint32_t nc=shifted.d[k]&1; shifted.d[k]=(shifted.d[k]>>1)|(c<<31); c=nc; } }
                            if(!u256prod_high_is_zero(&pr3) || (bits==64 && (pr3.d[2]||pr3.d[3]))){
                                if(!u128_is_zero(&shifted)){ put_str("error (overflow)\n"); return; }
                                // else: last bit consumed; square unused. Fall through.
                            } else {
                                for(int k=0;k<4;k++) cur_base.d[k]=pr3.d[k];
                            }
                            cur_exp=shifted;
                        }
                        r=res;
                    }
                }
            } else { put_str("error (op)\n"); return; }
            stack[++sp]=r;
        }
    }
    if(sp!=0){ put_str("error (expr)\n"); return; }
    u128_t res=stack[0];
    if(print_hex){ char hexb[36]; u128_to_hex_trim(&res, hexb); put_str(hexb); put('\n'); }
    else { char dec[40]; u128_to_dec(&res, dec); put_str(dec); put('\n'); }
#undef MAX_TOK
}

// ---- lamports / sol / amount / ui ----
// Exact decimal scaling on strings: no float, no bignum needed. Decimals are
// strict: [+-]?digits[.digits], full match. Fraction digits beyond the scale
// are error (precision); negatives are error (underflow).
static const uint64_t POW10_19[19]={1ULL,10ULL,100ULL,1000ULL,10000ULL,100000ULL,1000000ULL,10000000ULL,100000000ULL,1000000000ULL,10000000000ULL,100000000000ULL,1000000000000ULL,10000000000000ULL,100000000000000ULL,1000000000000000ULL,10000000000000000ULL,100000000000000000ULL,1000000000000000000ULL};

// Strict uint64: decimal or 0x-hex, full match, no sign (copied pattern).
static int parse_u64_strict(const char *s, uint64_t *out){
    while(isspace((unsigned char)*s)) s++;
    int hex=0;
    if(s[0]=='0'&&(s[1]=='x'||s[1]=='X')){ hex=1; s+=2; }
    if(!*s) return -1;
    uint64_t v=0;
    if(hex){
        if(!isxdigit((unsigned char)*s)) return -1;
        while(isxdigit((unsigned char)*s)){
            int d=hex_nibble(*s++);
            if(v > 0xFFFFFFFFFFFFFFFFULL/16) return -1;
            v=v*16+(unsigned)d;
        }
    } else {
        if(!isdigit((unsigned char)*s)) return -1;
        while(isdigit((unsigned char)*s)){
            int d=*s++-'0';
            if(v > 0xFFFFFFFFFFFFFFFFULL/10) return -1;
            uint64_t nv=v*10+(unsigned)d;
            if(nv < v) return -1;
            v=nv;
        }
    }
    while(isspace((unsigned char)*s)) s++;
    if(*s) return -1;
    *out=v;
    return 0;
}

// Prints raw/scale with `decimals` fractional digits, trailing zeros trimmed
// ("0" for zero, no decimal point when the fraction is zero/empty).
static void put_scaled(uint64_t raw, int decimals){
    uint64_t scale=POW10_19[decimals];
    uint64_t ip=raw/scale, fp=raw%scale;
    char ibuf[24]; int n=0;
    if(ip==0) ibuf[n++]='0';
    else { char t[24]; int m=0; while(ip){ t[m++]=(char)('0'+ip%10); ip/=10; } while(m) ibuf[n++]=t[--m]; }
    ibuf[n]=0; put_str(ibuf);
    if(decimals>0 && fp!=0){
        char fbuf[20];
        for(int i=decimals-1;i>=0;i--){ fbuf[i]=(char)('0'+fp%10); fp/=10; }
        int fl=decimals;
        while(fl>0 && fbuf[fl-1]=='0') fl--;
        put('.');
        for(int i=0;i<fl;i++) put(fbuf[i]);
    }
    put('\n');
}

// ui-decimal string -> integer raw = value * 10^scale. Errors: (bad dec),
// (underflow) on '-', (precision) when fraction digits exceed scale,
// (overflow) when the scaled value exceeds u64.
static int scale_decimal(const char *s, int scale, uint64_t *out){
    // Two passes: validate the whole shape first ([+-]?digits[.digits]),
    // then sign, then fraction length, then value. Same order as the oracle.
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
    uint64_t fp=0;
    for(const char *q=fp_start;q&&q<fp_start+nfrac;q++) fp=fp*10+(uint64_t)(*q-'0');
    while(nfrac<scale){ fp*=10; nfrac++; }
    uint64_t sc=POW10_19[scale];
    // result = ip*sc + fp <= u64max  <=>  ip <= (u64max-fp)/sc
    uint64_t lim=(0xFFFFFFFFFFFFFFFFULL-fp)/sc;
    const char *q=s; uint64_t ip=0;
    while(isdigit((unsigned char)*q)){
        uint64_t d=(uint64_t)(*q++-'0');
        if(ip > lim/10 || (ip == lim/10 && d > lim%10)) return -4;
        ip=ip*10+d;
    }
    *out=ip*sc+fp;
    return 0;
}

static void handle_lamports(const char *arg){
    char tmp[256]; cpy_cap(tmp, arg, sizeof(tmp));
    char *s=tmp; while(isspace((unsigned char)*s)) s++;
    if(!*s){ put_str("error (no input)\n"); return; }
    uint64_t v=0;
    int rc=scale_decimal(s,9,&v);
    if(rc==-1){ put_str("error (bad dec)\n"); return; }
    if(rc==-2){ put_str("error (underflow)\n"); return; }
    if(rc==-3){ put_str("error (precision)\n"); return; }
    if(rc==-4){ put_str("error (overflow)\n"); return; }
    char dec[24]; int n=0;
    if(v==0) dec[n++]='0';
    else { char t[24]; int m=0; while(v){ t[m++]=(char)('0'+v%10); v/=10; } while(m) dec[n++]=t[--m]; }
    dec[n]=0; put_str(dec); put('\n');
}

static void handle_sol(const char *arg){
    char tmp[256]; cpy_cap(tmp, arg, sizeof(tmp));
    char *s=tmp; while(isspace((unsigned char)*s)) s++;
    if(!*s){ put_str("error (no input)\n"); return; }
    uint64_t v=0;
    if(parse_u64_strict(s,&v)!=0){ put_str("error (bad dec)\n"); return; }
    put_scaled(v,9);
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
    if(v<0||v>18) return -2;
    *out=(int)v;
    return 0;
}

static void handle_amount(const char *arg){
    char tmp[256]; cpy_cap(tmp, arg, sizeof(tmp));
    char *t1,*t2;
    int sr=split_two(tmp,&t1,&t2);
    if(sr==-1){ put_str("error (no input)\n"); return; }
    if(sr==-2){ put_str("error (bad dec)\n"); return; }
    int dec=0, pr=parse_decimals(t2,&dec);
    if(pr==-1){ put_str("error (bad dec)\n"); return; }
    if(pr==-2){ put_str("error (range)\n"); return; }
    uint64_t v=0;
    int rc=scale_decimal(t1,dec,&v);
    if(rc==-1){ put_str("error (bad dec)\n"); return; }
    if(rc==-2){ put_str("error (underflow)\n"); return; }
    if(rc==-3){ put_str("error (precision)\n"); return; }
    if(rc==-4){ put_str("error (overflow)\n"); return; }
    char dbuf[24]; int n=0;
    if(v==0) dbuf[n++]='0';
    else { char t[24]; int m=0; while(v){ t[m++]=(char)('0'+v%10); v/=10; } while(m) dbuf[n++]=t[--m]; }
    dbuf[n]=0; put_str(dbuf); put('\n');
}

static void handle_ui(const char *arg){
    char tmp[256]; cpy_cap(tmp, arg, sizeof(tmp));
    char *t1,*t2;
    int sr=split_two(tmp,&t1,&t2);
    if(sr==-1){ put_str("error (no input)\n"); return; }
    if(sr==-2){ put_str("error (bad dec)\n"); return; }
    uint64_t v=0;
    if(parse_u64_strict(t1,&v)!=0){ put_str("error (bad dec)\n"); return; }
    int dec=0, pr=parse_decimals(t2,&dec);
    if(pr==-1){ put_str("error (bad dec)\n"); return; }
    if(pr==-2){ put_str("error (range)\n"); return; }
    put_scaled(v,dec);
}

// ---- Phase 2: addresses ----

// Resolve base58 | name | @file | 0x-hex (extension) to 32 bytes.
// Returns NULL on success, or the error suffix ("bad base58", ...).
// Names shadow base58 ("token" is a name, not 5 bytes). @file content is
// raw hex (no 0x), like eth's file_buf convention.
static const char *parse_hex32(const char *h, uint8_t out[32]){
    size_t hl=strlen(h);
    if(hl%2!=0) return "bad hex";
    for(size_t i=0;i<hl;i++) if(hex_nibble(h[i])<0) return "bad hex";
    if(hl!=64) return "bad length";
    for(size_t i=0;i<32;i++) out[i]=(hex_nibble(h[i*2])<<4)|hex_nibble(h[i*2+1]);
    return NULL;
}
static const char *parse_addr(const char *tok, uint8_t out[32]){
    if(tok[0]=='@'){
        const char *f=file_arg(tok);
        if(!f) return "no file";
        return parse_hex32(f,out);
    }
    if(tok[0]=='0'&&(tok[1]=='x'||tok[1]=='X')) return parse_hex32(tok+2,out);
    for(int i=0;i<SOL_NAMES_COUNT;i++){
        if(strcmp(tok,SOL_NAMES[i].name)==0){
            memcpy(out,SOL_NAMES[i].id,32);
            return NULL;
        }
    }
    // base58 (also catches bare non-hex, non-name tokens)
    size_t blen=0;
    uint8_t tmp[64];
    int rc=b58_dec(tmp,&blen,sizeof(tmp),tok);
    if(rc!=0) return "bad base58";
    if(blen!=32) return "bad length";
    memcpy(out,tmp,32);
    return NULL;
}

// Parse one pda seed token into out (32 bytes max). Returns NULL or an
// error suffix. Forms: str: hex: key: u8: u16le: u32le: u64le: u64be:
// and bare @file (hex bytes; the @file rule is generic over arguments).
static const char *parse_seed(const char *tok, uint8_t *out, size_t *outlen){
    if(tok[0]=='@'){
        const char *f=file_arg(tok);
        if(!f) return "no file";
        size_t hl=strlen(f);
        if(hl%2!=0) return "bad hex";
        if(hl/2>SOL_MAX_SEED_LEN) return "seed too long";
        for(size_t i=0;i<hl/2;i++){
            int hi=hex_nibble(f[i*2]), lo=hex_nibble(f[i*2+1]);
            if(hi<0||lo<0) return "bad hex";
            out[i]=(hi<<4)|lo;
        }
        *outlen=hl/2;
        return NULL;
    }
    if(strncmp(tok,"str:",4)==0){
        size_t l=strlen(tok+4);
        if(l>SOL_MAX_SEED_LEN) return "seed too long";
        memcpy(out,tok+4,l);
        *outlen=l;
        return NULL;
    }
    if(strncmp(tok,"hex:",4)==0){
        const char *h=tok+4;
        size_t hl=strlen(h);
        if(hl%2!=0) return "bad hex";
        if(hl/2>SOL_MAX_SEED_LEN) return "seed too long";
        for(size_t i=0;i<hl/2;i++){
            int hi=hex_nibble(h[i*2]), lo=hex_nibble(h[i*2+1]);
            if(hi<0||lo<0) return "bad hex";
            out[i]=(hi<<4)|lo;
        }
        *outlen=hl/2;
        return NULL;
    }
    if(strncmp(tok,"key:",4)==0){
        const char *e=parse_addr(tok+4,out);
        if(e) return e;
        *outlen=32;
        return NULL;
    }
    struct { const char *pre; int bytes; int be; } ints[]={
        {"u16le:",2,0},{"u32le:",4,0},{"u64le:",8,0},{"u64be:",8,1},{"u8:",1,0},
    };
    for(size_t k=0;k<sizeof(ints)/sizeof(ints[0]);k++){
        size_t pl=strlen(ints[k].pre);
        if(strncmp(tok,ints[k].pre,pl)==0){
            uint64_t v=0;
            if(parse_u64_strict(tok+pl,&v)!=0) return "bad dec";
            uint64_t max=(ints[k].bytes>=8)?0xFFFFFFFFFFFFFFFFULL:((1ULL<<(ints[k].bytes*8))-1);
            if(v>max) return "bad dec";
            if(ints[k].be){ for(int i=0;i<ints[k].bytes;i++) out[i]=(uint8_t)(v>>(8*(ints[k].bytes-1-i))); }
            else { for(int i=0;i<ints[k].bytes;i++) out[i]=(uint8_t)(v>>(8*i)); }
            *outlen=(size_t)ints[k].bytes;
            return NULL;
        }
    }
    return "bad seed";
}

static void put_b58_32(const uint8_t id[32]){
    // b58_txt is 1420 bytes; 32 bytes encode to at most 44 chars.
    if(b58_enc(b58_txt,sizeof(b58_txt),id,32)!=0){ put_str("error (too long)\n"); return; }
    put_str(b58_txt);
}

static void handle_key(const char *arg){
    char tmp[256]; cpy_cap(tmp, arg, sizeof(tmp));
    char *s=tmp; while(isspace((unsigned char)*s)) s++;
    char *e=s+strlen(s); while(e>s && isspace((unsigned char)e[-1])){ e--; *e=0; }
    if(!*s){ put_str("error (no input)\n"); return; }
    uint8_t id[32];
    const char *err=parse_addr(s,id);
    if(err){ put_str("error ("); put_str(err); put_str(")\n"); return; }
    put_str("0x");
    for(int i=0;i<32;i++) put_hex_byte(id[i]);
    put_str(sol_curve_is_on_curve(id)?" on_curve true\n":" on_curve false\n");
}


static void handle_pda(const char *arg){
    char *tmp = htmp; cpy_cap(tmp, arg, sizeof(htmp));
    // tokenize (program + seeds + optional bump-clause)
    char *toks[20]; int ntok=0;
    char *p=tmp;
    for(;;){
        while(isspace((unsigned char)*p)) p++;
        if(!*p) break;
        if(ntok>=20){ put_str("error (too many seeds)\n"); return; }
        toks[ntok++]=p;
        while(*p && !isspace((unsigned char)*p)) p++;
        if(*p) *p++=0;
    }
    if(ntok==0){ put_str("error (no input)\n"); return; }
    uint8_t program[32];
    const char *err=parse_addr(toks[0],program);
    if(err){ put_str("error ("); put_str(err); put_str(")\n"); return; }
    // bump-clause iff the second-to-last token is "bump" (n validated
    // after the seeds: left-to-right error order)
    int create=0, bump=0;
    int nseeds=ntok-1;
    if(ntok>=3 && strcmp(toks[ntok-2],"bump")==0){ create=1; nseeds=ntok-3; }
    // The chain counts the bump as a seed (solana-address create rejects
    // >16 total; a 16-user-seed find panics on-chain): at most 15 user
    // seeds. Verified against solana-address 2.6.1 source + empirically.
    if(nseeds>SOL_MAX_SEEDS-1){ put_str("error (too many seeds)\n"); return; }
    size_t seedlen=0;
    for(int i=0;i<nseeds;i++){
        uint8_t sb[32]; size_t sl=0;
        const char *e=parse_seed(toks[1+i],sb,&sl);
        if(e){ put_str("error ("); put_str(e); put_str(")\n"); return; }
        memcpy(pda_buf+seedlen,sb,sl);
        seedlen+=sl;
    }
    if(create){
        uint64_t n=0;
        // strict small uint, then 0..255 (decimals-style: malformed is
        // bad dec, out of range is range)
        const char *ns=toks[ntok-1];
        if(!isdigit((unsigned char)*ns)){ put_str("error (bad dec)\n"); return; }
        while(isdigit((unsigned char)*ns)){
            if(n<=255) n=n*10+(uint64_t)(*ns-'0');
            ns++;
        }
        if(*ns){ put_str("error (bad dec)\n"); return; }
        if(n>255){ put_str("error (range)\n"); return; }
        bump=(int)n;
    }
    memcpy(pda_buf+seedlen+1,program,32);
    memcpy(pda_buf+seedlen+1+32,SOL_PDA_MARKER,SOL_PDA_MARKER_LEN);
    size_t hlen=seedlen+1+32+SOL_PDA_MARKER_LEN;
    SHA256_CTX ctx; uint8_t digest[32];
    if(create){
        pda_buf[seedlen]=(uint8_t)bump;
        sha256_init(&ctx); sha256_update(&ctx,pda_buf,hlen); sha256_final(&ctx,digest);
        if(sol_curve_is_on_curve(digest)){ put_str("error (on curve)\n"); return; }
        put_b58_32(digest); put('\n');
        return;
    }
    for(int b=255;;b--){
        pda_buf[seedlen]=(uint8_t)b;
        sha256_init(&ctx); sha256_update(&ctx,pda_buf,hlen); sha256_final(&ctx,digest);
        if(!sol_curve_is_on_curve(digest)){
            put_b58_32(digest); put(' ');
            char nb[4]; int nl=0;
            if(b==0) nb[nl++]='0';
            else { char t[4]; int m=0,bv=b; while(bv){ t[m++]=(char)('0'+bv%10); bv/=10; } while(m) nb[nl++]=t[--m]; }
            nb[nl]=0; put_str(nb); put('\n');
            return;
        }
        if(b==0) break;
    }
    put_str("error (no pda)\n");  // unreachable: all 256 bumps on-curve
}

static void handle_seed(const char *arg){
    char *tmp = htmp; cpy_cap(tmp, arg, sizeof(htmp));
    char *t1,*t2,*t3;
    char *s=tmp;
    while(isspace((unsigned char)*s)) s++;
    if(!*s){ put_str("error (no input)\n"); return; }
    t1=s; while(*s && !isspace((unsigned char)*s)) s++;
    if(!*s){ put_str("error (no input)\n"); return; }
    *s++=0; while(isspace((unsigned char)*s)) s++;
    if(!*s){ put_str("error (no input)\n"); return; }
    t2=s; while(*s && !isspace((unsigned char)*s)) s++;
    if(!*s){ put_str("error (no input)\n"); return; }
    *s++=0; while(isspace((unsigned char)*s)) s++;
    if(!*s){ put_str("error (no input)\n"); return; }
    t3=s; while(*s && !isspace((unsigned char)*s)) s++;
    while(isspace((unsigned char)*s)) s++;
    if(*s){ put_str("error (bad dec)\n"); return; }
    char *e=t3; while(*e && !isspace((unsigned char)*e)) e++; *e=0;
    uint8_t base[32], owner[32];
    const char *er=parse_addr(t1,base);
    if(er){ put_str("error ("); put_str(er); put_str(")\n"); return; }
    uint8_t sd[32]; size_t sl=0;
    if(t2[0]=='@'){
        const char *f=file_arg(t2);
        if(!f){ put_str("error (no file)\n"); return; }
        size_t hl=strlen(f);
        if(hl%2!=0){ put_str("error (bad hex)\n"); return; }
        if(hl/2>SOL_MAX_SEED_LEN){ put_str("error (seed too long)\n"); return; }
        for(size_t i=0;i<hl/2;i++){
            int hi=hex_nibble(f[i*2]), lo=hex_nibble(f[i*2+1]);
            if(hi<0||lo<0){ put_str("error (bad hex)\n"); return; }
            sd[i]=(hi<<4)|lo;
        }
        sl=hl/2;
    } else {
        sl=strlen(t2);
        if(sl>SOL_MAX_SEED_LEN){ put_str("error (seed too long)\n"); return; }
        memcpy(sd,t2,sl);
    }
    er=parse_addr(t3,owner);
    if(er){ put_str("error ("); put_str(er); put_str(")\n"); return; }
    if(memcmp(owner+32-SOL_PDA_MARKER_LEN,SOL_PDA_MARKER,SOL_PDA_MARKER_LEN)==0){
        put_str("error (pda marker)\n"); return;
    }
    SHA256_CTX ctx; uint8_t digest[32];
    sha256_init(&ctx);
    sha256_update(&ctx,base,32);
    sha256_update(&ctx,sd,sl);
    sha256_update(&ctx,owner,32);
    sha256_final(&ctx,digest);
    put_b58_32(digest); put('\n');
}

// Associated-token-address derivation shared by ata and ix.
static int ata_addr(const uint8_t wallet[32], const uint8_t mint[32],
                    const uint8_t *token_prog, const uint8_t *ata_prog,
                    uint8_t out[32]){
    // seeds = wallet ‖ token_program ‖ mint; program = ata
    uint8_t *b=pda_buf;
    memcpy(b,wallet,32); memcpy(b+32,token_prog,32); memcpy(b+64,mint,32);
    memcpy(b+96+1,ata_prog,32);
    memcpy(b+96+1+32,SOL_PDA_MARKER,SOL_PDA_MARKER_LEN);
    size_t hlen=96+1+32+SOL_PDA_MARKER_LEN;
    SHA256_CTX ctx;
    for(int bump=255;;bump--){
        b[96]=(uint8_t)bump;
        sha256_init(&ctx); sha256_update(&ctx,b,hlen); sha256_final(&ctx,out);
        if(!sol_curve_is_on_curve(out)) return bump;
        if(bump==0) break;
    }
    return -1;
}

static void handle_ata(const char *arg){
    char tmp[512]; cpy_cap(tmp, arg, sizeof(tmp));
    char *toks[4]; int ntok=0;
    char *p=tmp;
    for(;;){
        while(isspace((unsigned char)*p)) p++;
        if(!*p) break;
        if(ntok>=4){ put_str("error (bad dec)\n"); return; }
        toks[ntok++]=p;
        while(*p && !isspace((unsigned char)*p)) p++;
        if(*p) *p++=0;
    }
    if(ntok<2){ put_str("error (no input)\n"); return; }
    if(ntok==3 && strcmp(toks[2],"token22")!=0){ put_str("error (bad op)\n"); return; }
    uint8_t wallet[32], mint[32];
    const char *er=parse_addr(toks[0],wallet);
    if(er){ put_str("error ("); put_str(er); put_str(")\n"); return; }
    er=parse_addr(toks[1],mint);
    if(er){ put_str("error ("); put_str(er); put_str(")\n"); return; }
    const uint8_t *token_prog=NULL, *ata_prog=NULL;
    for(int i=0;i<SOL_NAMES_COUNT;i++){
        if(strcmp(SOL_NAMES[i].name, ntok==3?"token22":"token")==0) token_prog=SOL_NAMES[i].id;
        if(strcmp(SOL_NAMES[i].name,"ata")==0) ata_prog=SOL_NAMES[i].id;
    }
    if(!token_prog||!ata_prog){ put_str("error (unknown name)\n"); return; }
    uint8_t digest[32];
    if(ata_addr(wallet,mint,token_prog,ata_prog,digest)<0){ put_str("error (no pda)\n"); return; }
    put_b58_32(digest); put('\n');
}

static void handle_names(const char *arg){
    (void)arg;  // trailing args ignored: this only dumps the table
    for(int i=0;i<SOL_NAMES_COUNT;i++){
        put_str(SOL_NAMES[i].name); put('=');
        put_b58_32(SOL_NAMES[i].id); put('\n');
    }
}

// ---- disc ----
static void handle_disc(const char *arg){
    char tmp[256]; cpy_cap(tmp, arg, sizeof(tmp));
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
    if(ntok<2){ put_str(ntok==0?"error (no input)\n":"error (bad op)\n"); return; }
    const char *pre=NULL;
    if(strcmp(toks[0],"ix")==0) pre="global:";
    else if(strcmp(toks[0],"account")==0) pre="account:";
    else if(strcmp(toks[0],"event")==0) pre="event:";
    else { put_str("error (bad op)\n"); return; }
    size_t nl=strlen(toks[1]);
    if(nl==0||nl>64){ put_str("error (bad name)\n"); return; }
    for(size_t i=0;i<nl;i++){
        char c=toks[1][i];
        if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_')){
            put_str("error (bad name)\n"); return;
        }
    }
    SHA256_CTX ctx; uint8_t out[32];
    sha256_init(&ctx);
    sha256_update(&ctx,(const uint8_t*)pre,strlen(pre));
    sha256_update(&ctx,(const uint8_t*)toks[1],nl);
    sha256_final(&ctx,out);
    put_str("0x");
    for(int i=0;i<8;i++) put_hex_byte(out[i]);
    put('\n');
}

// ---- fee ----
// fee = sigs*5000 + ceil(limit*price/1e6), saturating u64 (Agave
// compute_budget_limits::get_prioritization_fee + fee-structure default).
static void handle_fee(const char *arg){
    char tmp[256]; cpy_cap(tmp, arg, sizeof(tmp));
    char *toks[3]; int ntok=0;
    char *p=tmp;
    for(;;){
        while(isspace((unsigned char)*p)) p++;
        if(!*p) break;
        if(ntok>=3){ put_str("error (bad op)\n"); return; }
        toks[ntok++]=p;
        while(*p && !isspace((unsigned char)*p)) p++;
        if(*p) *p++=0;
    }
    if(ntok==0){ put_str("error (no input)\n"); return; }
    if(ntok==2){ put_str("error (bad op)\n"); return; }
    uint64_t sigs=0, limit=0, price=0;
    if(parse_u64_strict(toks[0],&sigs)!=0){ put_str("error (bad count)\n"); return; }
    if(ntok==3){
        if(parse_u64_strict(toks[1],&limit)!=0){ put_str("error (bad limit)\n"); return; }
        if(parse_u64_strict(toks[2],&price)!=0){ put_str("error (bad price)\n"); return; }
    }
    u128_t sigfee;
    u128_from_u64(&sigfee,sigs);
    u128_macc_small(&sigfee,5000u,0);
    u128_t pl, pr, add, prio, tot;
    u128_from_u64(&pl,price); u128_from_u64(&pr,limit);
    u256prod_t full;
    u128_mul_full(&full,&pl,&pr);
    for(int i=0;i<4;i++) prio.d[i]=full.d[i]; // u64*u64 fits u128
    u128_from_u64(&add,999999u);
    u128_add_carry(&prio,&prio,&add);
    u128_divmod_small(&prio,&prio,1000000u);
    int carry=u128_add_carry(&tot,&sigfee,&prio);
    char dec[48];
    if(carry||!u128_fits_u64(&tot)){
        // saturate like Agave's unwrap_or(u64::MAX)
        put_str("18446744073709551615\n");
        return;
    }
    u128_to_dec(&tot,dec);
    put_str(dec); put('\n');
}

// ---- rent ----
// (128 + len) * 6960 (solana-sdk rent; SIMD-0194 threshold-1.0 form).
#define RENT_MAX_LEN 10485760u
static void handle_rent(const char *arg){
    char tmp[256]; cpy_cap(tmp, arg, sizeof(tmp));
    char *s=tmp; while(isspace((unsigned char)*s)) s++;
    char *e=s+strlen(s); while(e>s && isspace((unsigned char)e[-1])){ e--; *e=0; }
    if(!*s){ put_str("error (no input)\n"); return; }
    for(char *q=s;*q;q++) if(isspace((unsigned char)*q)){ put_str("error (bad op)\n"); return; }
    uint64_t n=0;
    if(parse_u64_strict(s,&n)!=0){ put_str("error (bad length)\n"); return; }
    if(n>RENT_MAX_LEN){ put_str("error (too big)\n"); return; }
    u128_t v, tot;
    u128_from_u64(&v,n);
    u128_macc_small(&v,6960u,128u*6960u);
    tot=v;
    char dec[48];
    u128_to_dec(&tot,dec);
    put_str(dec); put('\n');
}

// ---- borsh ----
#define BORSH_MAX_TOKS 128
#define BORSH_BUF 2048



static void handle_borsh(const char *arg){
    char *tmp = htmp; cpy_cap(tmp, arg, sizeof(htmp));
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

// ---- ix ----
static void ix_key(const uint8_t id[32], int signer, int writable){
    put_b58_32(id);
    put(' '); put(signer?'s':'-');
    put(' '); put(writable?'w':'-');
    put('\n');
}
static void ix_head(const uint8_t *data, size_t n, unsigned nkeys){
    put_str("0x");
    for(size_t i=0;i<n;i++) put_hex_byte(data[i]);
    put('\n');
    char nb[16]; int l=0; unsigned v=nkeys;
    do { nb[l++]='0'+(v%10); v/=10; } while(v);
    for(int i=l-1;i>=0;i--) put(nb[i]);
    put('\n');
}
static const uint8_t *ix_name(const char *n){
    for(int i=0;i<SOL_NAMES_COUNT;i++) if(strcmp(SOL_NAMES[i].name,n)==0) return SOL_NAMES[i].id;
    return NULL;
}
static void ix_u64le(uint8_t *d, uint64_t v){ for(int i=0;i<8;i++) d[i]=(uint8_t)(v>>(8*i)); }
static void ix_u32le(uint8_t *d, uint32_t v){ for(int i=0;i<4;i++) d[i]=(uint8_t)(v>>(8*i)); }

// Parse one ix address token (names, base58, hex, @file-hex).
static const char *ix_addr(const char *tok, uint8_t out[32]){ return parse_addr(tok,out); }
static void ix_err(const char *e){ put_str("error ("); put_str(e); put_str(")\n"); }
// Trailing multisig signers, solana-py __add_signers style: no extras ->
// owner is the signer; extras -> owner readonly + each extra a signer.
static void ix_signers(const uint8_t owner[32], uint8_t extra[][32], int nextra){
    if(nextra==0){ ix_key(owner,1,0); return; }
    ix_key(owner,0,0);
    for(int i=0;i<nextra;i++) ix_key(extra[i],1,0);
}

#define IX_MAX_TOKS 16

static void handle_ix(const char *arg){
    char *tmp = htmp; cpy_cap(tmp, arg, sizeof(htmp));
    char *toks[IX_MAX_TOKS]; int ntok=0;
    char *p=tmp;
    for(;;){
        while(isspace((unsigned char)*p)) p++;
        if(!*p) break;
        if(ntok>=IX_MAX_TOKS){ put_str("error (bad op)\n"); return; }
        toks[ntok++]=p;
        while(*p && !isspace((unsigned char)*p)) p++;
        if(*p) *p++=0;
    }
    if(ntok==0){ put_str("error (no input)\n"); return; }
    const char *op=toks[0];
    const char *er;
    uint64_t a1,a2;
    // system.*
    if(strcmp(op,"system.transfer")==0){
        if(ntok!=4){ put_str("error (bad op)\n"); return; }
        uint8_t from[32],to[32];
        if((er=ix_addr(toks[1],from))) return ix_err(er);
        if((er=ix_addr(toks[2],to))) return ix_err(er);
        if(parse_u64_strict(toks[3],&a1)!=0){ put_str("error (bad dec)\n"); return; }
        uint8_t d[12]; ix_u32le(d,2); ix_u64le(d+4,a1);
        ix_head(d,12,2);
        ix_key(from,1,1); ix_key(to,0,1);
        return;
    }
    if(strcmp(op,"system.create_account")==0){
        if(ntok!=6){ put_str("error (bad op)\n"); return; }
        uint8_t from[32],nw[32],own[32];
        if((er=ix_addr(toks[1],from))) return ix_err(er);
        if((er=ix_addr(toks[2],nw))) return ix_err(er);
        if(parse_u64_strict(toks[3],&a1)!=0){ put_str("error (bad dec)\n"); return; }
        if(parse_u64_strict(toks[4],&a2)!=0){ put_str("error (bad dec)\n"); return; }
        if((er=ix_addr(toks[5],own))) return ix_err(er);
        uint8_t d[52]; ix_u32le(d,0); ix_u64le(d+4,a1); ix_u64le(d+12,a2); memcpy(d+20,own,32);
        ix_head(d,52,2);
        ix_key(from,1,1); ix_key(nw,1,1);
        return;
    }
    if(strcmp(op,"system.allocate")==0){
        if(ntok!=3){ put_str("error (bad op)\n"); return; }
        uint8_t ad[32];
        if((er=ix_addr(toks[1],ad))) return ix_err(er);
        if(parse_u64_strict(toks[2],&a1)!=0){ put_str("error (bad dec)\n"); return; }
        uint8_t d[12]; ix_u32le(d,8); ix_u64le(d+4,a1);
        ix_head(d,12,1);
        ix_key(ad,1,1);
        return;
    }
    if(strcmp(op,"system.assign")==0){
        if(ntok!=3){ put_str("error (bad op)\n"); return; }
        uint8_t ad[32],own[32];
        if((er=ix_addr(toks[1],ad))) return ix_err(er);
        if((er=ix_addr(toks[2],own))) return ix_err(er);
        uint8_t d[36]; ix_u32le(d,1); memcpy(d+4,own,32);
        ix_head(d,36,1);
        ix_key(ad,1,1);
        return;
    }
    // token.* / token22.* checked ops: <fixed addrs> amount decimals [signers...]
    // (no strcpy/strcat anywhere: picolibc's word-at-a-time strcpy faults
    // on unaligned addresses, so match the dotted name by prefix + suffix.)
    struct { const char *name; uint8_t tag; int nfixed; } tops[]={
        {"transfer_checked",12,4},{"approve_checked",13,4},{"mint_to_checked",14,3},
        {"burn_checked",15,3},{"close_account",9,3},{"sync_native",17,1},
    };
    {
        const char *suffix=NULL;
        if(strncmp(op,"token.",6)==0) suffix=op+6;
        else if(strncmp(op,"token22.",8)==0) suffix=op+8;
        if(suffix) for(size_t ti=0;ti<sizeof(tops)/sizeof(tops[0]);ti++){
            if(strcmp(suffix,tops[ti].name)!=0) continue;
            int nf=tops[ti].nfixed;
            int neednum=(tops[ti].tag==9||tops[ti].tag==17)?0:2;
            if(ntok<1+nf+neednum){ put_str("error (bad op)\n"); return; }
            for(int i=0;i<nf;i++) if((er=ix_addr(toks[1+i],ix_ids[i]))) return ix_err(er);
            uint64_t amt=0; uint8_t dec=0;
            if(neednum){
                if(parse_u64_strict(toks[1+nf],&amt)!=0){ put_str("error (bad dec)\n"); return; }
                uint64_t dd;
                if(parse_u64_strict(toks[2+nf],&dd)!=0||dd>255){ put_str("error (bad dec)\n"); return; }
                dec=(uint8_t)dd;
            }
            int nsign=ntok-1-nf-neednum;
            if(tops[ti].tag==17&&nsign!=0){ put_str("error (bad op)\n"); return; }
            for(int i=0;i<nsign;i++) if((er=ix_addr(toks[1+nf+neednum+i],ix_ids[nf+i]))) return ix_err(er);
            if(strcmp(tops[ti].name,"transfer_checked")==0){
                uint8_t d[10]; d[0]=12; ix_u64le(d+1,amt); d[9]=dec;
                ix_head(d,10,(unsigned)(3+(nsign?1+nsign:1)));
                ix_key(ix_ids[0],0,1); ix_key(ix_ids[2],0,0); ix_key(ix_ids[1],0,1);
                ix_signers(ix_ids[3],ix_ids+nf,nsign);
            }else if(strcmp(tops[ti].name,"approve_checked")==0){
                uint8_t d[10]; d[0]=13; ix_u64le(d+1,amt); d[9]=dec;
                ix_head(d,10,(unsigned)(3+(nsign?1+nsign:1)));
                ix_key(ix_ids[0],0,1); ix_key(ix_ids[1],0,0); ix_key(ix_ids[2],0,0);
                ix_signers(ix_ids[3],ix_ids+nf,nsign);
            }else if(strcmp(tops[ti].name,"mint_to_checked")==0){
                uint8_t d[10]; d[0]=14; ix_u64le(d+1,amt); d[9]=dec;
                ix_head(d,10,(unsigned)(2+(nsign?1+nsign:1)));
                ix_key(ix_ids[0],0,1); ix_key(ix_ids[1],0,1);
                ix_signers(ix_ids[2],ix_ids+nf,nsign);
            }else if(strcmp(tops[ti].name,"burn_checked")==0){
                uint8_t d[10]; d[0]=15; ix_u64le(d+1,amt); d[9]=dec;
                ix_head(d,10,(unsigned)(2+(nsign?1+nsign:1)));
                ix_key(ix_ids[0],0,1); ix_key(ix_ids[1],0,1);
                ix_signers(ix_ids[2],ix_ids+nf,nsign);
            }else if(strcmp(tops[ti].name,"close_account")==0){
                uint8_t d[1]; d[0]=9;
                ix_head(d,1,(unsigned)(2+(nsign?1+nsign:1)));
                ix_key(ix_ids[0],0,1); ix_key(ix_ids[1],0,1);
                ix_signers(ix_ids[2],ix_ids+nf,nsign);
            }else{ // sync_native
                uint8_t d[1]; d[0]=17;
                ix_head(d,1,1);
                ix_key(ix_ids[0],0,1);
            }
            return;
        }
    }
    // ata.create / ata.create_idempotent [+ token22]
    if(strcmp(op,"ata.create")==0||strcmp(op,"ata.create_idempotent")==0){
        int idem=strcmp(op,"ata.create_idempotent")==0;
        if(ntok<4||ntok>5){ put_str("error (bad op)\n"); return; }
        int use22=0;
        if(ntok==5){
            if(strcmp(toks[4],"token22")!=0){ put_str("error (bad op)\n"); return; }
            use22=1;
        }
        uint8_t funding[32],wallet[32],mint[32];
        if((er=ix_addr(toks[1],funding))) return ix_err(er);
        if((er=ix_addr(toks[2],wallet))) return ix_err(er);
        if((er=ix_addr(toks[3],mint))) return ix_err(er);
        const uint8_t *tprog=ix_name(use22?"token22":"token"), *aprog=ix_name("ata");
        const uint8_t *sys=ix_name("system"), *rent=ix_name("rent");
        if(!tprog||!aprog||!sys||!rent){ put_str("error (unknown name)\n"); return; }
        uint8_t ata[32];
        if(ata_addr(wallet,mint,tprog,aprog,ata)<0){ put_str("error (no pda)\n"); return; }
        if(idem){ uint8_t d[1]={1}; ix_head(d,1,6); }
        else ix_head(NULL,0,7);
        ix_key(funding,1,1); ix_key(ata,0,1); ix_key(wallet,0,0); ix_key(mint,0,0);
        ix_key(sys,0,0); ix_key(tprog,0,0);
        if(!idem) ix_key(rent,0,0);
        return;
    }
    // compute.*
    if(strcmp(op,"compute.set_compute_unit_limit")==0){
        if(ntok!=2){ put_str("error (bad op)\n"); return; }
        if(parse_u64_strict(toks[1],&a1)!=0||a1>0xFFFFFFFFu){ put_str("error (bad dec)\n"); return; }
        uint8_t d[5]; d[0]=2; ix_u32le(d+1,(uint32_t)a1);
        ix_head(d,5,0);
        return;
    }
    if(strcmp(op,"compute.set_compute_unit_price")==0){
        if(ntok!=2){ put_str("error (bad op)\n"); return; }
        if(parse_u64_strict(toks[1],&a1)!=0){ put_str("error (bad dec)\n"); return; }
        uint8_t d[9]; d[0]=3; ix_u64le(d+1,a1);
        ix_head(d,9,0);
        return;
    }
    // memo <text|@file> <signer>
    if(strcmp(op,"memo")==0){
        if(ntok!=3){ put_str("error (bad op)\n"); return; }
        const char *text=toks[1];

        size_t tlen;
        if(text[0]=='@'){
            const char *f=file_arg(text);
            if(!f){ put_str("error (no file)\n"); return; }
            size_t hl=strlen(f);
            if(hl%2!=0||hl/2>sizeof(memotxt)){ put_str(hl%2?"error (bad hex)\n":"error (too big)\n"); return; }
            for(size_t i=0;i<hl/2;i++){
                int hi=hex_nibble(f[i*2]), lo=hex_nibble(f[i*2+1]);
                if(hi<0||lo<0){ put_str("error (bad hex)\n"); return; }
                memotxt[i]=(char)((hi<<4)|lo);
            }
            tlen=hl/2; text=memotxt;
        }else tlen=strlen(text);
        uint8_t signer[32];
        if((er=ix_addr(toks[2],signer))) return ix_err(er);
        ix_head((const uint8_t*)text,tlen,1);
        ix_key(signer,1,1);
        return;
    }
    put_str("error (bad op)\n");
}

// ---- x402 (SVM payment exact check) ----
// Verifies a serialised (bincode) Solana transaction as an x402 payment:
//   x402 check <tx|0xhex|@file> <recipient> <mint> <amount> <decimals>
// Rules: exactly one TransferChecked (SPL Token or Token-2022) whose
// dest is the ATA of (recipient, mint) under that ix's token program;
// amount (u64) and decimals (u8) match; every other instruction is a
// compute-budget or memo-v1 instruction, nothing else; the fee payer
// (account 0) is not the transfer authority. Prints "ok" or
// "fail <reasons>" in fixed order: lookup count dest mint amount
// decimals payer other. Legacy messages and V0 with empty address
// lookups verify; V0 with lookups fails `lookup` (loaded accounts
// are not in the bytes); V1 (0x81) fails `version` (fail closed,
// no V1 parser); higher tags are bad tx like solders. Trailing bytes
// after the message are
// ignored, matching solders. Wire violations are error (bad tx).
// Signatures are skipped, never verified (out of scope: the network
// checks them); only the payment shape is exact-checked here.
typedef struct { const uint8_t *b; size_t n, p; int bad; } txr_t;
static uint32_t tx_u8(txr_t *r){
    if(r->p>=r->n){ r->bad=1; return 0; }
    return r->b[r->p++];
}
static uint32_t tx_cu16(txr_t *r){ // short-vec compact u16
    uint32_t v=0, sh=0;
    for(int i=0;i<3;i++){
        uint32_t c=tx_u8(r);
        if(r->bad) return 0;
        v|=(c&0x7F)<<sh;
        if(!(c&0x80)) return v;
        sh+=7;
    }
    r->bad=1; return 0;
}
static void tx_skip(txr_t *r, size_t n){
    if(r->p+n>r->n || r->p+n<r->p){ r->bad=1; return; }
    r->p+=n;
}
static int tx_is_prog(const uint8_t keys[32], const char *name){
    for(int i=0;i<SOL_NAMES_COUNT;i++)
        if(strcmp(SOL_NAMES[i].name,name)==0)
            return memcmp(keys,SOL_NAMES[i].id,32)==0;
    return 0;
}
static void handle_x402(const char *arg){
    char *tmp = htmp; cpy_cap(tmp, arg, sizeof(htmp));
    char *toks[6]; int ntok=0;
    char *p=tmp;
    for(;;){
        while(isspace((unsigned char)*p)) p++;
        if(!*p) break;
        if(ntok>=6){ put_str("error (bad op)\n"); return; }
        toks[ntok++]=p;
        while(*p && !isspace((unsigned char)*p)) p++;
        if(*p) *p++=0;
    }
    if(ntok==0){ put_str("error (no input)\n"); return; }
    if(strcmp(toks[0],"check")!=0){ put_str("error (bad op)\n"); return; }
    if(ntok!=6){ put_str("error (bad op)\n"); return; }
    uint8_t recip[32], mint[32];
    const char *er;
    if((er=parse_addr(toks[2],recip))){ put_str("error ("); put_str(er); put_str(")\n"); return; }
    if((er=parse_addr(toks[3],mint))){ put_str("error ("); put_str(er); put_str(")\n"); return; }
    uint64_t amount, dec64;
    if(parse_u64_strict(toks[4],&amount)){ put_str("error (bad dec)\n"); return; }
    if(parse_u64_strict(toks[5],&dec64) || dec64>255){ put_str("error (bad dec)\n"); return; }
    // Tx bytes into sha_data (exclusive staging, like handle_sha256).
    size_t tlen=0;
    if(toks[1][0]=='@'){
        const char *f=file_arg(toks[1]);
        if(!f){ put_str("error (no file)\n"); return; }
        const char *h=f;
        if(h[0]=='0'&&(h[1]=='x'||h[1]=='X')) h+=2;
        size_t hl=strlen(h);
        if(hl%2!=0){ put_str("error (bad hex)\n"); return; }
        if(hl/2>sizeof(sha_data)){ put_str("error (too long)\n"); return; }
        for(size_t i=0;i<hl/2;i++){
            int hi=hex_nibble(h[i*2]), lo=hex_nibble(h[i*2+1]);
            if(hi<0||lo<0){ put_str("error (bad hex)\n"); return; }
            sha_data[i]=(uint8_t)((hi<<4)|lo);
        }
        tlen=hl/2;
    } else if(toks[1][0]=='0'&&(toks[1][1]=='x'||toks[1][1]=='X')){
        const char *h=toks[1]+2;
        size_t hl=strlen(h);
        if(hl%2!=0){ put_str("error (bad hex)\n"); return; }
        if(hl/2>sizeof(sha_data)){ put_str("error (too long)\n"); return; }
        for(size_t i=0;i<hl/2;i++){
            int hi=hex_nibble(h[i*2]), lo=hex_nibble(h[i*2+1]);
            if(hi<0||lo<0){ put_str("error (bad hex)\n"); return; }
            sha_data[i]=(uint8_t)((hi<<4)|lo);
        }
        tlen=hl/2;
    } else { put_str("error (bad tx)\n"); return; }
    txr_t r={sha_data,tlen,0,0};
    uint32_t nsig=tx_cu16(&r);
    tx_skip(&r,(size_t)nsig*64);
    int v0=0;
    if(r.p<r.n && (r.b[r.p]&0x80)){
        uint8_t vb=r.b[r.p++];
        if(vb==0x80) v0=1;
        else if(vb==0x81){ put_str("fail version\n"); return; } // V1: fail closed
        else { put_str("error (bad tx)\n"); return; } // solders: bad tag
    }
    uint32_t nreq=tx_u8(&r), nrs=tx_u8(&r), nru=tx_u8(&r);
    (void)nreq; (void)nrs; (void)nru; // sig bytes are skipped, never verified
    uint32_t nkeys=tx_cu16(&r);
    size_t key_off=r.p;
    tx_skip(&r,(size_t)nkeys*32);
    tx_skip(&r,32); // blockhash
    if(r.bad){ put_str("error (bad tx)\n"); return; }
    uint32_t nix=tx_cu16(&r);
    int ntc=0, f_other=0;
    uint32_t tc_prog=0, tc_ai[4]={0,0,0,0};
    size_t tc_doff=0;
    int tc_is22=0;
    for(uint32_t i=0;i<nix && !r.bad;i++){
        uint32_t pi=tx_u8(&r);
        uint32_t na=tx_cu16(&r);
        size_t aoff=r.p;
        tx_skip(&r,na);
        uint32_t dl=tx_cu16(&r);
        size_t doff=r.p;
        tx_skip(&r,dl);
        if(r.bad) break;
        const uint8_t *pk=NULL;
        if(pi<nkeys) pk=sha_data+key_off+(size_t)pi*32;
        int istok=pk && (tx_is_prog(pk,"token") || tx_is_prog(pk,"token22"));
        if(istok && na==4 && dl==10 && sha_data[doff]==12){
            if(ntc==0){
                tc_prog=pi;
                tc_ai[0]=sha_data[aoff]; tc_ai[1]=sha_data[aoff+1];
                tc_ai[2]=sha_data[aoff+2]; tc_ai[3]=sha_data[aoff+3];
                tc_doff=doff; tc_is22=tx_is_prog(pk,"token22");
            }
            ntc++;
            continue;
        }
        if(!(pk && (tx_is_prog(pk,"compute") || tx_is_prog(pk,"memo")))) f_other=1;
    }
    int f_lookup=0;
    if(v0 && !r.bad){
        uint32_t nl=tx_cu16(&r);
        if(nl>0) f_lookup=1;
        for(uint32_t i=0;i<nl && !r.bad;i++){
            tx_skip(&r,32);
            tx_skip(&r,tx_cu16(&r));
            tx_skip(&r,tx_cu16(&r));
        }
    }
    if(r.bad){ put_str("error (bad tx)\n"); return; }
    // Out-of-range TC indices fail their field check (solders parses
    // them fine; only buffer overruns are bad tx). tc_prog < nkeys
    // always (counted TCs resolved their program).
    int f_count=(ntc!=1), f_dest=1, f_mint=1, f_amt=1, f_dec=1, f_pay=1;
    if(ntc>0){
        const uint8_t *k0=nkeys>0?sha_data+key_off:NULL;
        const uint8_t *kmint=tc_ai[1]<nkeys?sha_data+key_off+(size_t)tc_ai[1]*32:NULL;
        const uint8_t *kdest=tc_ai[2]<nkeys?sha_data+key_off+(size_t)tc_ai[2]*32:NULL;
        const uint8_t *kown=tc_ai[3]<nkeys?sha_data+key_off+(size_t)tc_ai[3]*32:NULL;
        if(kmint && memcmp(kmint,mint,32)==0) f_mint=0;
        uint64_t tamt=0;
        for(int i=0;i<8;i++) tamt|=(uint64_t)sha_data[tc_doff+1+i]<<(8*i);
        if(tamt==amount) f_amt=0;
        if(sha_data[tc_doff+9]==(uint8_t)dec64) f_dec=0;
        if(k0 && kown && memcmp(k0,kown,32)!=0) f_pay=0;
        uint8_t ata[32];
        const uint8_t *tprog=NULL, *aprog=NULL;
        for(int i=0;i<SOL_NAMES_COUNT;i++){
            if(strcmp(SOL_NAMES[i].name,tc_is22?"token22":"token")==0) tprog=SOL_NAMES[i].id;
            if(strcmp(SOL_NAMES[i].name,"ata")==0) aprog=SOL_NAMES[i].id;
        }
        if(kdest && tprog && aprog && ata_addr(recip,mint,tprog,aprog,ata)>=0
        && memcmp(kdest,ata,32)==0) f_dest=0;
    }
    if(!(f_lookup|f_count|f_dest|f_mint|f_amt|f_dec|f_pay|f_other)){ put_str("ok\n"); return; }
    put_str("fail");
    if(f_lookup) put_str(" lookup");
    // (version returns early above; it never joins a list)
    if(f_count) put_str(" count");
    if(f_dest) put_str(" dest");
    if(f_mint) put_str(" mint");
    if(f_amt) put_str(" amount");
    if(f_dec) put_str(" decimals");
    if(f_pay) put_str(" payer");
    if(f_other) put_str(" other");
    put('\n');
}

// ---- help ----
static void handle_help(const char *arg){
    (void)arg;
    put_str(
"sha256 <text|0xhex|'quoted'|@file>\n"
"b58 enc|dec <text|@file>\n"
"u64|u128 <expr>\n"
"lamports|sol|amount|ui <value...>\n"
"key <base58|name>\n"
"pda <program> <seed>... [bump <n>]\n"
"seed <base> <seed-string> <owner>\n"
"ata <wallet> <mint> [token22]\n"
"names\n"
"disc ix <snake>|account <Camel>|event <Camel>\n"
"borsh enc <schema> <values...>\n"
"borsh dec <schema> <hex|@file>\n"
"ix <builder> <args...> (system.* token.* token22.* ata.* compute.* memo)\n"
"fee <signatures> [cu_limit cu_price] (signatures include precompile-verified ones)\n"
"rent <data_bytes>\n"
"x402 check <tx|0xhex|@file> <recipient|@file> <mint|@file> <amount> <decimals> (bridge: file the addrs too, bare hex)\n"
"help\n");
}

// ---- dispatch ----
static int is_subcmd(const char *w){
    return strcmp(w,"sha256")==0||strcmp(w,"b58")==0||strcmp(w,"u64")==0||strcmp(w,"u128")==0
        ||strcmp(w,"lamports")==0||strcmp(w,"sol")==0||strcmp(w,"amount")==0||strcmp(w,"ui")==0
        ||strcmp(w,"key")==0||strcmp(w,"pda")==0||strcmp(w,"seed")==0||strcmp(w,"ata")==0
        ||strcmp(w,"names")==0||strcmp(w,"disc")==0||strcmp(w,"borsh")==0||strcmp(w,"ix")==0
        ||strcmp(w,"fee")==0||strcmp(w,"rent")==0||strcmp(w,"x402")==0||strcmp(w,"help")==0;
}

void handle_sol_cmd(const char *cmd){
    char *line = sol_line; cpy_cap(line, cmd, sizeof(sol_line));
    char *p=line;
    while(isspace((unsigned char)*p)) p++;
    char *head=p;
    while(*p && !isspace((unsigned char)*p)) p++;
    if(*p){ *p++=0; }
    char *arg=p;
    // Optional "sol " prefix (bridge/spill form): strip only when the next
    // word is a known subcommand, so bare "sol <lamports>" still converts.
    if(strcmp(head,"sol")==0){
        char *q=arg;
        while(isspace((unsigned char)*q)) q++;
        char *w=q;
        while(*q && !isspace((unsigned char)*q)) q++;
        char saved=*q; *q=0;
        if(is_subcmd(w)){ head=w; arg=q+1; }  // keep w terminated
        else { *q=saved; }
    }
    if(strcmp(head,"sha256")==0) handle_sha256(arg);
    else if(strcmp(head,"b58")==0) handle_b58(arg);
    else if(strcmp(head,"u64")==0) handle_uint(arg,64);
    else if(strcmp(head,"u128")==0) handle_uint(arg,128);
    else if(strcmp(head,"lamports")==0) handle_lamports(arg);
    else if(strcmp(head,"sol")==0) handle_sol(arg);
    else if(strcmp(head,"amount")==0) handle_amount(arg);
    else if(strcmp(head,"ui")==0) handle_ui(arg);
    else if(strcmp(head,"key")==0) handle_key(arg);
    else if(strcmp(head,"pda")==0) handle_pda(arg);
    else if(strcmp(head,"seed")==0) handle_seed(arg);
    else if(strcmp(head,"ata")==0) handle_ata(arg);
    else if(strcmp(head,"names")==0) handle_names(arg);
    else if(strcmp(head,"disc")==0) handle_disc(arg);
    else if(strcmp(head,"borsh")==0) handle_borsh(arg);
    else if(strcmp(head,"ix")==0) handle_ix(arg);
    else if(strcmp(head,"fee")==0) handle_fee(arg);
    else if(strcmp(head,"rent")==0) handle_rent(arg);
    else if(strcmp(head,"x402")==0) handle_x402(arg);
    else if(strcmp(head,"help")==0) handle_help(arg);
    else { put_str("error (unknown cmd)\n"); }
}

#undef sha_data
#undef b58_bin
#undef b58_txt
#undef pda_buf
#undef borsh_bin
#undef borsh_txt
#undef borsh_filetxt
#undef ix_ids
#undef memotxt
#undef sol_line
#undef htmp
// Pins: the union members above must keep the lane's exact sizes.
_Static_assert(sizeof(((sol_scratch_t*)0)->sha_data) == 2048, "sol sha_data");
_Static_assert(sizeof(((sol_scratch_t*)0)->b58_bin) == 1024, "sol b58_bin");
_Static_assert(sizeof(((sol_scratch_t*)0)->b58_txt) == 1420, "sol b58_txt");
_Static_assert(sizeof(((sol_scratch_t*)0)->pda_buf) == 16*32+1+32+21, "sol pda_buf");
_Static_assert(sizeof(((sol_scratch_t*)0)->borsh_bin) == BORSH_BUF, "sol borsh_bin");
_Static_assert(sizeof(((sol_scratch_t*)0)->ix_ids) == IX_MAX_TOKS*32, "sol ix_ids");
_Static_assert(sizeof(((sol_scratch_t*)0)->memotxt) == 2048, "sol memotxt");
_Static_assert(sizeof(((sol_scratch_t*)0)->sol_line) == 2048, "sol line");
_Static_assert(sizeof(((sol_scratch_t*)0)->htmp) == 2048, "sol htmp");
