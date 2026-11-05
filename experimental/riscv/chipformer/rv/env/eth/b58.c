// Base58 (Bitcoin alphabet) for sol. Ours; see b58.h.
#include "b58.h"

static const char ALPH[] = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";

int b58_enc(char *out, size_t outcap, const uint8_t *in, size_t inlen){
    size_t z0=0;
    while(z0<inlen && in[z0]==0) z0++;
    // worst case: ceil((inlen-z0)*138/100)+1 chars + NUL
    if(outcap < (inlen-z0)*138/100 + z0 + 2) return -1;
    // Sized for the handler cap (B58_MAX_BIN=256 in nops.c, the only
    // caller): 256 bytes in, ceil(256*138/100)+1 = 355 chars out.
    // Combined-image RAM note: the 1024/1420 originals did not fit
    // eth-near's RAM next to evm.0; behavior identical under the cap.
    static unsigned char work[256];
    static char digits[356];
    if(inlen > sizeof(work)) return -1;
    for(size_t i=0;i<inlen;i++) work[i]=in[i];
    size_t nd=0, i=z0;
    while(i<inlen){
        unsigned rem=0;
        for(size_t j=i;j<inlen;j++){ unsigned cur=(rem<<8)|work[j]; work[j]=(unsigned char)(cur/58); rem=cur%58; }
        digits[nd++]=ALPH[rem];
        while(i<inlen && work[i]==0) i++;
    }
    size_t p=0;
    for(size_t k=0;k<z0;k++) out[p++]='1';
    while(nd>0) out[p++]=digits[--nd];
    out[p]=0;
    return 0;
}

int b58_dec(uint8_t *out, size_t *outlen, size_t outcap, const char *s){
    static signed char rev[256];
    static int init=0;
    if(!init){ for(int i=0;i<256;i++) rev[i]=-1; for(int i=0;ALPH[i];i++) rev[(unsigned char)ALPH[i]]=i; init=1; }
    size_t n=0;
    while(s[n]) n++;
    size_t z=0;
    while(z<n && s[z]=='1') z++;
    // 352, not 1420 (eth-near RAM): inputs past 351 chars always
    // fail (z+m > 256 for every split: n = z+(n-z) <= 351 whenever
    // z+m <= 256), so -2 lands identically; m peaks at 352 only past
    // the outcap check, which -2s the same way. Verified by gate-1.
    static unsigned char work[352];
    if(n > sizeof(work)) return -2;
    size_t m=0;
    for(size_t i=z;i<n;i++){
        int d=rev[(unsigned char)s[i]];
        if(d<0) return -1;
        unsigned carry=(unsigned)d;
        for(size_t j=0;j<m;j++){ unsigned cur=work[j]*58+carry; work[j]=(unsigned char)cur; carry=cur>>8; }
        while(carry){ if(m>=sizeof(work)) return -2; work[m++]=(unsigned char)carry; carry>>=8; }
    }
    if(z+m > outcap) return -2;
    size_t p=0;
    for(size_t i=0;i<z;i++) out[p++]=0;
    while(m>0) out[p++]=work[--m];
    *outlen=p;
    return 0;
}
