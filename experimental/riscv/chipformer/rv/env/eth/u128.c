// Narrowed copy of env/eth/u256.c (see env/sol/PROVENANCE.md): 8 limbs -> 4,
// 256-bit widths -> 128, 78-digit decimal max -> 39 digits. Only the ops the
// sol u64/u128 commands need; EVM extras (signed, shifts, addmod, ...) dropped.
#include "u128.h"
#include <string.h>
#include <ctype.h>

void u128_zero(u128_t *a) { for(int i=0;i<4;i++) a->d[i]=0; }
void u128_one(u128_t *a) { u128_zero(a); a->d[0]=1; }
int u128_is_zero(const u128_t *a){ for(int i=0;i<4;i++) if(a->d[i]) return 0; return 1; }
int u128_cmp(const u128_t *a, const u128_t *b){ for(int i=3;i>=0;i--){ if(a->d[i]<b->d[i]) return -1; if(a->d[i]>b->d[i]) return 1; } return 0; }
int u128_fits_u64(const u128_t *a){ return a->d[2]==0 && a->d[3]==0; }

int u128_add_carry(u128_t *r, const u128_t *a, const u128_t *b){
    uint64_t c=0;
    for(int i=0;i<4;i++){ uint64_t s=(uint64_t)a->d[i]+b->d[i]+c; r->d[i]=(uint32_t)s; c=s>>32; }
    return (int)c;
}
int u128_sub_borrow(u128_t *r, const u128_t *a, const u128_t *b){
    uint64_t c=0;
    for(int i=0;i<4;i++){ uint64_t bi=(uint64_t)b->d[i]+c; uint64_t s=(uint64_t)a->d[i]-bi; r->d[i]=(uint32_t)s; c=(a->d[i] < bi)?1:0; }
    return (int)c;
}
void u128_from_u64(u128_t *a, uint64_t v){ a->d[0]=(uint32_t)v; a->d[1]=(uint32_t)(v>>32); a->d[2]=0; a->d[3]=0; }

// schoolbook mul -> full 256-bit product (narrowed from u256_mul512)
void u128_mul_full(u256prod_t *r, const u128_t *a, const u128_t *b){
    uint64_t acc[8]={0};
    for(int i=0;i<4;i++){
        uint64_t carry=0;
        for(int j=0;j<4;j++){
            int k=i+j;
            uint64_t prod=(uint64_t)a->d[i]*b->d[j];
            uint64_t sum=acc[k]+ (prod & 0xFFFFFFFFULL) + carry;
            acc[k]=sum & 0xFFFFFFFFULL;
            carry = (sum>>32) + (prod>>32);
            int kk=k+1;
            while(carry){
                if(kk>=8) break;
                uint64_t s=acc[kk]+ (carry & 0xFFFFFFFFULL);
                uint64_t carry_next = (s>>32) + (carry>>32);
                acc[kk]=s & 0xFFFFFFFFULL;
                carry=carry_next;
                kk++;
                if(carry==0) break;
            }
        }
    }
    for(int i=0;i<8;i++) r->d[i]=(uint32_t)acc[i];
}
int u256prod_high_is_zero(const u256prod_t *a){ for(int i=4;i<8;i++) if(a->d[i]) return 0; return 1; }

// unsigned divmod: binary long division
void u128_divmod(u128_t *q, u128_t *rem, const u128_t *num, const u128_t *den){
    if(u128_is_zero(den)){
        if(q) u128_zero(q);
        if(rem) *rem=*num;
        return;
    }
    if(q) u128_zero(q);
    u128_t r; u128_zero(&r);
    int nbits = u128_bitlen(num);
    int dbits = u128_bitlen(den);
    if(nbits < dbits){
        if(rem) *rem=*num;
        return;
    }
    for(int i=nbits-1; i>=0; --i){
        uint32_t c=0;
        for(int k=0;k<4;k++){ uint32_t nc = r.d[k]>>31; r.d[k]=(r.d[k]<<1)|c; c=nc; }
        int word = i/32, bit = i%32;
        uint32_t nb = (num->d[word]>>bit)&1;
        r.d[0] |= nb;
        if(u128_cmp(&r, den) >=0){
            u128_t tmp;
            u128_sub_borrow(&tmp, &r, den);
            r=tmp;
            if(q){
                q->d[word] |= (1u<<bit);
            }
        }
    }
    if(rem) *rem=r;
}

void u128_shl(u128_t *r, const u128_t *a, uint32_t shift){
    u128_zero(r);
    if(shift>=128) return;
    uint32_t ws=shift/32, bs=shift%32;
    for(int i=3;i>=0;i--){
        int src = i - (int)ws;
        if(src<0) continue;
        uint32_t v = a->d[src] << bs;
        if(bs && src>0) v |= a->d[src-1] >> (32-bs);
        r->d[i]=v;
    }
}
int u128_bitlen(const u128_t *a){
    for(int i=3;i>=0;i--) if(a->d[i]) return i*32 + 32 - __builtin_clz(a->d[i]);
    return 0;
}

// parsing
static int hexval(char c){
    if(c>='0'&&c<='9') return c-'0';
    if(c>='a'&&c<='f') return c-'a'+10;
    if(c>='A'&&c<='F') return c-'A'+10;
    return -1;
}
int u128_parse_hex(u128_t *r, const char *s){
    while(isspace((unsigned char)*s)) s++;
    if(s[0]=='0'&&(s[1]=='x'||s[1]=='X')) s+=2;
    size_t len=0;
    const char *p=s;
    while(hexval(*p)>=0) { len++; p++; }
    while(isspace((unsigned char)*p)) p++;
    if(*p) return -1; // trailing garbage (the tokenizer pre-validates)
    if(len==0){ u128_zero(r); return 0; }
    if(len>32) return -1;
    u128_zero(r);
    // 8 nibbles per step: accumulate one limb, then one whole-value shift.
    size_t pos=0, head=len%8;
    if(head==0) head=8;
    for(;;){
        uint32_t w=0;
        for(size_t k=0;k<head;k++) w=(w<<4)|(uint32_t)hexval(s[pos++]);
        u128_t tmp; u128_shl(&tmp, r, (uint32_t)(head*4)); *r=tmp;
        r->d[0] |= w;
        if(pos>=len) break;
        head=8;
    }
    return 0;
}
// r = r*mul + add (mod 2^128) with single-limb operands.
void u128_macc_small(u128_t *r, uint32_t mul, uint32_t add){
    uint64_t carry=add;
    for(int i=0;i<4;i++){ uint64_t t=(uint64_t)r->d[i]*mul+carry; r->d[i]=(uint32_t)t; carry=t>>32; }
}
int u128_dec_fits(const char *s){
    while(isspace((unsigned char)*s)) s++;
    if(*s=='-'||*s=='+') s++;
    while(*s=='0') s++;
    size_t n=0; const char *p=s;
    while(isdigit((unsigned char)*p)){ n++; p++; }
    if(n==0) return 1;
    if(n>39) return 0;
    if(n<39) return 1;
    return strncmp(s, "340282366920938463463374607431768211455", 39) <= 0;
}

int u128_parse_dec(u128_t *r, const char *s){
    static const uint32_t POW10[10]={1,10,100,1000,10000,100000,1000000,10000000,100000000,1000000000};
    while(isspace((unsigned char)*s)) s++;
    int neg=0;
    if(*s=='-'){ neg=1; s++; }
    else if(*s=='+') s++;
    if(!isdigit((unsigned char)*s)) return -1;
    u128_zero(r);
    // 9 digits per step: one single-limb multiply-accumulate.
    uint32_t chunk=0; int n=0;
    while(isdigit((unsigned char)*s)){
        chunk = chunk*10 + (uint32_t)(*s - '0'); n++; s++;
        if(n==9){ u128_macc_small(r, 1000000000u, chunk); chunk=0; n=0; }
    }
    if(n) u128_macc_small(r, POW10[n], chunk);
    while(isspace((unsigned char)*s)) s++;
    if(*s) return -1;
    if(neg){
        // two's complement negate (mod 2^128); callers decide if negatives are legal
        u128_t z; u128_zero(&z);
        u128_t nr; u128_sub_borrow(&nr, &z, r); *r=nr;
    }
    return 0;
}
void u128_to_hex(const u128_t *a, char out[33]){
    const char *hexd="0123456789abcdef";
    for(int i=3;i>=0;i--){
        uint32_t w=a->d[i];
        for(int j=3;j>=0;j--){
            uint32_t b=(w>>(j*8))&0xFF;
            int idx = (3-i)*8 + (3-j)*2;
            out[idx]=hexd[b>>4];
            out[idx+1]=hexd[b&0xF];
        }
    }
    out[32]=0;
}
void u128_to_hex_trim(const u128_t *a, char *out){
    char tmp[33]; u128_to_hex(a,tmp);
    int first_nonzero=0;
    while(first_nonzero<32 && tmp[first_nonzero]=='0') first_nonzero++;
    out[0]='0'; out[1]='x';
    // Byte loop, not strcpy: picolibc's strcpy uses word loads/stores and the
    // machine faults on misaligned LW/SW; out+2 is rarely word-aligned.
    int p=2;
    if(first_nonzero==32){ out[p++]='0'; }
    else { for(int i=first_nonzero;i<32;i++) out[p++]=tmp[i]; }
    out[p]=0;
}
void u128_to_dec(const u128_t *a, char *out){
    if(u128_is_zero(a)){ out[0]='0'; out[1]=0; return; }
    // 9 digits per step: divide by 10^9 at most 5 times (2^128 < 10^39).
    u128_t v=*a;
    uint32_t groups[5]; int ng=0;
    while(!u128_is_zero(&v)){
        u128_t q; groups[ng++] = u128_divmod_small(&q, &v, 1000000000u);
        v=q;
    }
    char *p=out;
    uint32_t g=groups[ng-1]; // most significant group: no padding
    char tmp[10]; int n=0;
    do { tmp[n++]=(char)('0'+g%10); g/=10; } while(g);
    while(n) *p++=tmp[--n];
    for(int i=ng-2;i>=0;i--){
        uint32_t gg=groups[i];
        for(int k=8;k>=0;k--){ p[k]=(char)('0'+gg%10); gg/=10; }
        p+=9;
    }
    *p=0;
}
uint32_t u128_divmod_small(u128_t *q, const u128_t *a, uint32_t divisor){
    uint64_t rem=0;
    u128_t qq; u128_zero(&qq);
    for(int i=3;i>=0;i--){
        uint64_t cur = (rem<<32) | a->d[i];
        uint32_t qd = (uint32_t)(cur / divisor);
        rem = cur % divisor;
        qq.d[i]=qd;
    }
    if(q) *q=qq;
    return (uint32_t)rem;
}
