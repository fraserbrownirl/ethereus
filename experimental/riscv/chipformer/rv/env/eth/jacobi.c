// Binary (Stein-style) Jacobi symbol. Ours; see jacobi.h.
//
// Correctness: each swap applies quadratic reciprocity exactly once
// ((a|n)(n|a) = -1 iff both = 3 mod 4); each removed factor of 2 applies
// (2|n) = -1 iff n mod 8 is 3 or 5; subtraction preserves the symbol by
// periodicity. Ends with a = 0, where (0|n) = 1 iff n = 1.
#include "jacobi.h"

const uint32_t JACOBI_P[8] = {
    0xFFFFFFEDu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
    0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x7FFFFFFFu,
};

static int is_zero8(const uint32_t a[8]){
    for(int i=0;i<8;i++) if(a[i]) return 0;
    return 1;
}

static int is_one8(const uint32_t a[8]){
    if(a[0]!=1) return 0;
    for(int i=1;i<8;i++) if(a[i]) return 0;
    return 1;
}

// -1, 0, 1
static int cmp8(const uint32_t a[8], const uint32_t b[8]){
    for(int i=7;i>=0;i--){
        if(a[i]<b[i]) return -1;
        if(a[i]>b[i]) return 1;
    }
    return 0;
}

static void swap8(uint32_t a[8], uint32_t b[8]){
    for(int i=0;i<8;i++){ uint32_t t=a[i]; a[i]=b[i]; b[i]=t; }
}

// a >>= 1
static void shr1_8(uint32_t a[8]){
    uint32_t c=0;
    for(int i=7;i>=0;i--){ uint32_t nc=a[i]&1; a[i]=(a[i]>>1)|(c<<31); c=nc; }
}

// a -= b, requires a >= b.
static void sub8(uint32_t a[8], const uint32_t b[8]){
    uint64_t borrow=0;
    for(int i=0;i<8;i++){
        uint64_t sub=(uint64_t)b[i]+borrow;
        uint64_t cur=a[i];
        a[i]=(uint32_t)(cur-sub);
        borrow=(cur<sub)?1:0;
    }
}

int jacobi_8(uint32_t a[8], uint32_t n[8]){
    int j=1;
    for(;;){
        if(is_zero8(a)) break;
        while(!(a[0]&1)){
            shr1_8(a);
            uint32_t r=n[0]&7;
            if(r==3||r==5) j=-j;
        }
        swap8(a,n);
        if((a[0]&3)==3 && (n[0]&3)==3) j=-j;
        if(cmp8(a,n)<0){
            swap8(a,n);
            if((a[0]&3)==3 && (n[0]&3)==3) j=-j;
        }
        sub8(a,n);  // a >= n, both odd; a-n is even (or zero)
    }
    return is_one8(n) ? j : 0;
}
