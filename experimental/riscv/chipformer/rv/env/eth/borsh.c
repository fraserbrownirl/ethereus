// Borsh schema v1 codec for sol (see borsh.h). Written directly for sol.
#include "borsh.h"
#include "b58.h"
#include "u128.h"
#include <string.h>

#define BNODES 64
#define BDEPTH 3

typedef enum { T_U, T_I, T_BOOL, T_PUBKEY, T_STR, T_VEC, T_OPT, T_ARR, T_TUP, T_ENUM } tkind_t;
typedef struct {
    tkind_t k;
    int width;      // ints: bytes; arr: N; enum: nvariants; tup: arity
    int child;      // vec/opt/arr: element node; tup/enum: first child link
    int next;       // sibling link for tup children / enum variant payloads
    int npay;       // enum variant payload arity (variant header nodes)
} bnode_t;

static bnode_t pool[BNODES];
static int npool;

static int new_node(tkind_t k){
    if(npool>=BNODES) return -1;
    int i=npool++;
    pool[i].k=k; pool[i].width=0; pool[i].child=-1; pool[i].next=-1; pool[i].npay=0;
    return i;
}

// ---- schema parse ----
typedef struct { const char *p; } cur_t;
static void skip_ws(cur_t *c){ while(*c->p==' '||*c->p=='\t') c->p++; }

static int parse_type(cur_t *c, int depth); // fwd

static int parse_ident(cur_t *c, char *out, size_t cap){
    size_t n=0;
    while((*c->p>='A'&&*c->p<='Z')||(*c->p>='a'&&*c->p<='z')||(*c->p>='0'&&*c->p<='9')||*c->p=='_'){
        if(n+1<cap) out[n]=*c->p;
        n++; c->p++;
    }
    if(n==0||n+1>cap) return -1;
    out[n]=0;
    return 0;
}

static int parse_num(cur_t *c, unsigned long *v){
    unsigned long x=0; int n=0;
    while(*c->p>='0'&&*c->p<='9'){ x=x*10+(unsigned long)(*c->p-'0'); if(x>1000000) return -1; c->p++; n++; }
    if(!n) return -1;
    *v=x;
    return 0;
}

// chain one child link (tup children / enum variant payload lists)
static int chain_append(int head, int node){
    if(head<0) return node;
    int t=head;
    while(pool[t].next>=0) t=pool[t].next;
    pool[t].next=node;
    return head;
}

static int parse_type(cur_t *c, int depth){
    skip_ws(c);
    if(*c->p=='['){ // [T;N]
        if(depth>=BDEPTH) return -1;
        c->p++;
        int el=parse_type(c,depth+1);
        if(el<0) return -1;
        skip_ws(c);
        if(*c->p!=';') return -1;
        c->p++; skip_ws(c);
        unsigned long n;
        if(parse_num(c,&n)!=0||n>64) return -1;
        skip_ws(c);
        if(*c->p!=']') return -1;
        c->p++;
        int t=new_node(T_ARR);
        if(t<0) return -1;
        pool[t].width=(int)n; pool[t].child=el;
        return t;
    }
    if(*c->p=='('){ // (T,..)
        if(depth>=BDEPTH) return -1;
        c->p++;
        int head=-1, arity=0;
        for(;;){
            int el=parse_type(c,depth+1);
            if(el<0) return -1;
            head=chain_append(head,el);
            arity++;
            if(arity>8) return -1;
            skip_ws(c);
            if(*c->p==','){ c->p++; continue; }
            if(*c->p==')'){ c->p++; break; }
            return -1;
        }
        int t=new_node(T_TUP);
        if(t<0) return -1;
        pool[t].width=arity; pool[t].child=head;
        return t;
    }
    char id[32];
    if(parse_ident(c,id,sizeof(id))!=0) return -1;
    if(strcmp(id,"bool")==0) return new_node(T_BOOL);
    if(strcmp(id,"pubkey")==0) return new_node(T_PUBKEY);
    if(strcmp(id,"string")==0) return new_node(T_STR);
    if(id[0]=='u'||id[0]=='i'){
        long bits=0;
        for(const char *q=id+1;*q;q++){ if(*q<'0'||*q>'9') return -1; bits=bits*10+(*q-'0'); }
        if(bits!=8&&bits!=16&&bits!=32&&bits!=64&&bits!=128) return -1;
        if(id[1]==0) return -1;
        int t=new_node(id[0]=='u'?T_U:T_I);
        if(t<0) return -1;
        pool[t].width=(int)(bits/8);
        return t;
    }
    if(strcmp(id,"vec")==0||strcmp(id,"option")==0){
        if(depth>=BDEPTH) return -1;
        skip_ws(c);
        if(*c->p!='<') return -1;
        c->p++;
        int el=parse_type(c,depth+1);
        if(el<0) return -1;
        skip_ws(c);
        if(*c->p!='>') return -1;
        c->p++;
        int t=new_node(strcmp(id,"vec")==0?T_VEC:T_OPT);
        if(t<0) return -1;
        pool[t].child=el;
        return t;
    }
    if(strcmp(id,"enum")==0){
        if(depth>=BDEPTH) return -1;
        skip_ws(c);
        if(*c->p!='{') return -1;
        c->p++;
        int t=new_node(T_ENUM);
        if(t<0) return -1;
        int nvar=0, vhead=-1;
        for(;;){
            skip_ws(c);
            char vn[32];
            if(parse_ident(c,vn,sizeof(vn))!=0) return -1;
            int vh=new_node(T_TUP); // variant header: payload list in child
            if(vh<0) return -1;
            skip_ws(c);
            int npay=0, phead=-1;
            if(*c->p=='('){
                c->p++;
                for(;;){
                    int el=parse_type(c,depth+1);
                    if(el<0) return -1;
                    phead=chain_append(phead,el);
                    npay++;
                    if(npay>8) return -1;
                    skip_ws(c);
                    if(*c->p==','){ c->p++; continue; }
                    if(*c->p==')'){ c->p++; break; }
                    return -1;
                }
                skip_ws(c);
            }
            pool[vh].child=phead; pool[vh].npay=npay;
            vhead=chain_append(vhead,vh);
            nvar++;
            if(nvar>16) return -1;
            if(*c->p==','){ c->p++; continue; }
            if(*c->p=='}'){ c->p++; break; }
            return -1;
        }
        if(nvar==0) return -1;
        pool[t].child=vhead; pool[t].width=nvar;
        return t;
    }
    return -1;
}

static int parse_schema(const char *s){
    npool=0;
    cur_t c={s};
    int t=parse_type(&c,0);
    if(t<0) return -1;
    skip_ws(&c);
    if(*c.p) return -1;
    return t;
}

// ---- value helpers ----
static int hexval(char c){
    if(c>='0'&&c<='9') return c-'0';
    if(c>='a'&&c<='f') return c-'a'+10;
    if(c>='A'&&c<='F') return c-'A'+10;
    return -1;
}

// 1<<shift (u128_shl zeroes its output first, so never shift in place).
static void pow2(u128_t *r, uint32_t shift){
    u128_t one;
    u128_one(&one);
    u128_shl(r,&one,shift);
}

static int parse_u64tok(const char *s, uint64_t *v){
    if(s[0]=='0'&&(s[1]=='x'||s[1]=='X')){
        s+=2;
        if(!*s) return -1;
        uint64_t x=0;
        for(;*s;s++){ int n=hexval(*s); if(n<0) return -1; if(x>0x0FFFFFFFFFFFFFFFULL) return -1; x=(x<<4)|(uint64_t)n; }
        *v=x;
        return 0;
    }
    if(!*s) return -1;
    uint64_t x=0;
    for(;*s;s++){ if(*s<'0'||*s>'9') return -1; unsigned d=(unsigned)(*s-'0'); if(x>1844674407370955161ULL||(x==1844674407370955161ULL&&d>5)) return -1; x=x*10+d; }
    *v=x;
    return 0;
}

// int token -> width bytes LE in out. neg allowed only for signed.
static int parse_int_tok(const char *s, int width, int issigned, uint8_t *out){
    int neg=0;
    if(s[0]=='-'){ if(!issigned) return -1; neg=1; s++; }
    else if(s[0]=='+'){ s++; }
    if(!*s) return -1;
    u128_t m;
    int rc;
    if(s[0]=='0'&&(s[1]=='x'||s[1]=='X')){
        if(!s[2]||hexval(s[2])<0) return -1; // bare 0x is not zero
        rc=u128_parse_hex(&m,s);
    }
    else {
        if(!u128_dec_fits(s)) return -1; // else the magnitude wraps mod 2**128
        rc=u128_parse_dec(&m,s);
    }
    if(rc!=0) return -1;
    if(neg){
        // magnitude must fit: <= 2**(8w-1)
        u128_t lim; u128_zero(&lim);
        if(width>=16){ // 2**127: d3 = 0x80000000
            lim.d[3]=0x80000000u;
        }else{
            pow2(&lim,(uint32_t)(8*width-1));
        }
        if(u128_cmp(&m,&lim)>0) return -1;
        // out = 2**(8w) - m
        u128_t pw; u128_zero(&pw);
        if(width>=16){ /* 2**128 wraps: out = -m mod 2**128 */ }
        else pow2(&pw,(uint32_t)(8*width));
        u128_t r;
        if(width>=16){ u128_t z; u128_zero(&z); u128_sub_borrow(&r,&z,&m); }
        else u128_sub_borrow(&r,&pw,&m);
        for(int i=0;i<width;i++) out[i]=(uint8_t)(r.d[i/4]>>(8*(i%4)));
        return 0;
    }
    u128_t lim; u128_zero(&lim);
    if(issigned){
        if(width>=16){ lim.d[3]=0x7FFFFFFFu; lim.d[2]=lim.d[1]=lim.d[0]=0xFFFFFFFFu; }
        else { pow2(&lim,(uint32_t)(8*width-1)); u128_t one, t; u128_one(&one); u128_sub_borrow(&t,&lim,&one); lim=t; }
    }else{
        if(width>=16){ lim.d[3]=lim.d[2]=lim.d[1]=lim.d[0]=0xFFFFFFFFu; }
        else if(width==8){ lim.d[1]=lim.d[0]=0xFFFFFFFFu; }
        else { pow2(&lim,(uint32_t)(8*width)); u128_t one, t; u128_one(&one); u128_sub_borrow(&t,&lim,&one); lim=t; }
    }
    if(u128_cmp(&m,&lim)>0) return -1;
    for(int i=0;i<width;i++) out[i]=(uint8_t)(m.d[i/4]>>(8*(i%4)));
    return 0;
}

static int parse_pubkey_tok(const char *s, uint8_t out[32]){
    if(s[0]=='0'&&(s[1]=='x'||s[1]=='X')){
        s+=2;
        if(strlen(s)!=64) return -1;
        for(int i=0;i<32;i++){ int hi=hexval(s[i*2]),lo=hexval(s[i*2+1]); if(hi<0||lo<0) return -1; out[i]=(hi<<4)|lo; }
        return 0;
    }
    size_t bl=0;
    if(b58_dec(out,&bl,32,s)!=0) return -1;
    if(bl!=32) return -1;
    return 0;
}

int utf8_valid(const uint8_t *s, size_t n){
    size_t i=0;
    while(i<n){
        uint8_t c=s[i];
        size_t need;
        uint32_t cp;
        if(c<0x80){ i++; continue; }
        else if((c&0xE0)==0xC0){ need=1; cp=c&0x1F; }
        else if((c&0xF0)==0xE0){ need=2; cp=c&0x0F; }
        else if((c&0xF8)==0xF0){ need=3; cp=c&0x07; }
        else return 0;
        if(i+need>=n) return 0;
        for(size_t k=1;k<=need;k++){ uint8_t d=s[i+k]; if((d&0xC0)!=0x80) return 0; cp=(cp<<6)|(d&0x3F); }
        if((need==1&&cp<0x80)||(need==2&&cp<0x800)||(need==3&&cp<0x10000)) return 0;
        if(cp>0x10FFFF||(cp>=0xD800&&cp<=0xDFFF)) return 0;
        i+=need+1;
    }
    return 1;
}

// ---- encode ----
typedef struct { char **vals; int nvals; int pos; uint8_t *out; size_t cap; size_t len; } enc_t;

static int enc_reserve(enc_t *e, size_t n){
    if(e->len+n>e->cap||e->len+n<e->len) return -1;
    return 0;
}

static const char *enc_node(enc_t *e, int t);
static const char *enc_list_rep(enc_t *e, int el, int n);

static const char *enc_list(enc_t *e, int head){
    for(int c=head;c>=0;c=pool[c].next){
        const char *er=enc_node(e,c);
        if(er) return er;
    }
    return NULL;
}

static const char *enc_node(enc_t *e, int t){
    bnode_t *n=&pool[t];
    const char *tok;
    uint8_t tmp[32];
    switch(n->k){
    case T_U:
    case T_I:
        if(e->pos>=e->nvals) return "bad value";
        tok=e->vals[e->pos++];
        if(parse_int_tok(tok,n->width,n->k==T_I,tmp)!=0) return "bad value";
        if(enc_reserve(e,(size_t)n->width)!=0) return "too big";
        memcpy(e->out+e->len,tmp,(size_t)n->width);
        e->len+=(size_t)n->width;
        return NULL;
    case T_BOOL:
        if(e->pos>=e->nvals) return "bad value";
        tok=e->vals[e->pos++];
        if(enc_reserve(e,1)!=0) return "too big";
        if(strcmp(tok,"true")==0) e->out[e->len++]=1;
        else if(strcmp(tok,"false")==0) e->out[e->len++]=0;
        else return "bad value";
        return NULL;
    case T_PUBKEY:
        if(e->pos>=e->nvals) return "bad value";
        tok=e->vals[e->pos++];
        if(parse_pubkey_tok(tok,tmp)!=0) return "bad value";
        if(enc_reserve(e,32)!=0) return "too big";
        memcpy(e->out+e->len,tmp,32);
        e->len+=32;
        return NULL;
    case T_STR:
        if(e->pos>=e->nvals) return "bad value";
        tok=e->vals[e->pos++];
        {
            size_t l=strlen(tok);
            if(!utf8_valid((const uint8_t*)tok,l)) return "bad utf8";
            if(l>0xFFFFFFFFu) return "too big";
            if(enc_reserve(e,4+l)!=0) return "too big";
            e->out[e->len]=(uint8_t)l; e->out[e->len+1]=(uint8_t)(l>>8);
            e->out[e->len+2]=(uint8_t)(l>>16); e->out[e->len+3]=(uint8_t)(l>>24);
            memcpy(e->out+e->len+4,tok,l);
            e->len+=4+l;
        }
        return NULL;
    case T_VEC:
        if(e->pos>=e->nvals) return "bad value";
        {
            uint64_t cnt;
            if(parse_u64tok(e->vals[e->pos++],&cnt)!=0||cnt>1000000) return "bad value";
            if(enc_reserve(e,4)!=0) return "too big";
            size_t at=e->len;
            e->out[at]=(uint8_t)cnt; e->out[at+1]=(uint8_t)(cnt>>8);
            e->out[at+2]=(uint8_t)(cnt>>16); e->out[at+3]=(uint8_t)(cnt>>24);
            e->len+=4;
            for(uint64_t i=0;i<cnt;i++){
                const char *er=enc_node(e,n->child);
                if(er) return er;
            }
        }
        return NULL;
    case T_OPT:
        if(e->pos>=e->nvals) return "bad value";
        tok=e->vals[e->pos++];
        if(strcmp(tok,"none")==0){
            if(enc_reserve(e,1)!=0) return "too big";
            e->out[e->len++]=0;
            return NULL;
        }
        if(strcmp(tok,"some")!=0) return "bad value";
        if(enc_reserve(e,1)!=0) return "too big";
        e->out[e->len++]=1;
        return enc_node(e,n->child);
    case T_ARR:
        return enc_list_rep(e,n->child,n->width);
    case T_TUP:
        return enc_list(e,n->child);
    case T_ENUM:
        if(e->pos>=e->nvals) return "bad value";
        {
            uint64_t idx;
            if(parse_u64tok(e->vals[e->pos++],&idx)!=0||idx>255) return "bad value";
            int vh=n->child;
            for(uint64_t i=0;i<idx;i++){ if(vh<0) return "bad value"; vh=pool[vh].next; }
            if(vh<0||idx>=(uint64_t)n->width) return "bad value";
            if(enc_reserve(e,1)!=0) return "too big";
            e->out[e->len++]=(uint8_t)idx;
            return enc_list(e,pool[vh].child);
        }
    }
    return "bad value";
}

static const char *enc_list_rep(enc_t *e, int el, int n){
    for(int i=0;i<n;i++){
        const char *er=enc_node(e,el);
        if(er) return er;
    }
    return NULL;
}

const char *borsh_enc(const char *schema, char **vals, int nvals,
                      uint8_t *out, size_t cap, size_t *outlen){
    int t=parse_schema(schema);
    if(t<0) return "unsupported type";
    enc_t e={vals,nvals,0,out,cap,0};
    const char *er=enc_node(&e,t);
    if(er) return er;
    if(e.pos!=e.nvals) return "bad value";
    *outlen=e.len;
    return NULL;
}

// ---- decode ----
typedef struct { const uint8_t *in; size_t inlen; size_t pos; char *out; size_t cap; size_t len; int sp; } dec_t;

static int dec_space(dec_t *d){
    if(d->sp){
        if(d->len+1>=d->cap) return -1;
        d->out[d->len++]=' ';
    }
    d->sp=1;
    return 0;
}

static int dec_emit(dec_t *d, const char *s, size_t n){
    if(dec_space(d)!=0) return -1;
    if(d->len+n>=d->cap) return -1;
    memcpy(d->out+d->len,s,n);
    d->len+=n;
    return 0;
}

static int dec_take(dec_t *d, uint8_t *dst, size_t n){
    if(d->pos+n>d->inlen||d->pos+n<d->pos) return -1;
    memcpy(dst,d->in+d->pos,n);
    d->pos+=n;
    return 0;
}

static const char *dec_node(dec_t *d, int t);

static const char *dec_list(dec_t *d, int head){
    for(int c=head;c>=0;c=pool[c].next){
        const char *er=dec_node(d,c);
        if(er) return er;
    }
    return NULL;
}

static const char *dec_node(dec_t *d, int t){
    bnode_t *n=&pool[t];
    uint8_t tmp[32];
    char num[48];
    switch(n->k){
    case T_U:
    case T_I: {
        if(dec_take(d,tmp,(size_t)n->width)!=0) return "bad data";
        u128_t v; u128_zero(&v);
        for(int i=0;i<n->width&&i<16;i++) v.d[i/4]|=(uint32_t)tmp[i]<<(8*(i%4));
        if(n->k==T_I && (tmp[n->width-1]&0x80)){
            // negative: print -(2**(8w) - v)
            u128_t pw, mag;
            u128_zero(&pw);
            if(n->width>=16){ u128_t z; u128_zero(&z); u128_sub_borrow(&mag,&z,&v); }
            else { pow2(&pw,(uint32_t)(8*n->width)); u128_sub_borrow(&mag,&pw,&v); }
            u128_to_dec(&mag,num);
            if(dec_space(d)!=0) return "too big";
            if(d->len+1+strlen(num)>=d->cap) return "too big";
            d->out[d->len++]='-';
            memcpy(d->out+d->len,num,strlen(num));
            d->len+=strlen(num);
            return NULL;
        }
        u128_to_dec(&v,num);
        if(dec_emit(d,num,strlen(num))!=0) return "too big";
        return NULL;
    }
    case T_BOOL: {
        if(dec_take(d,tmp,1)!=0) return "bad data";
        if(tmp[0]!=0&&tmp[0]!=1) return "bad data";
        const char *s=tmp[0]?"true":"false";
        if(dec_emit(d,s,strlen(s))!=0) return "too big";
        return NULL;
    }
    case T_PUBKEY: {
        if(dec_take(d,tmp,32)!=0) return "bad data";
        char b58[48];
        if(b58_enc(b58,sizeof(b58),tmp,32)!=0) return "too big";
        if(dec_emit(d,b58,strlen(b58))!=0) return "too big";
        return NULL;
    }
    case T_STR: {
        uint8_t lb[4];
        if(dec_take(d,lb,4)!=0) return "bad data";
        uint32_t l=(uint32_t)lb[0]|((uint32_t)lb[1]<<8)|((uint32_t)lb[2]<<16)|((uint32_t)lb[3]<<24);
        if(l>d->inlen-d->pos) return "bad data";  // subtraction: no 32-bit wrap (pos<=inlen)
        if(!utf8_valid(d->in+d->pos,l)) return "bad utf8";
        if(dec_space(d)!=0) return "too big";
        if(d->len+2+2*(size_t)l>=d->cap) return "too big";
        d->out[d->len++]='0'; d->out[d->len++]='x';
        static const char *hx="0123456789abcdef";
        for(uint32_t i=0;i<l;i++){ d->out[d->len++]=hx[d->in[d->pos+i]>>4]; d->out[d->len++]=hx[d->in[d->pos+i]&0xF]; }
        d->pos+=l;
        return NULL;
    }
    case T_VEC: {
        uint8_t lb[4];
        if(dec_take(d,lb,4)!=0) return "bad data";
        uint32_t l=(uint32_t)lb[0]|((uint32_t)lb[1]<<8)|((uint32_t)lb[2]<<16)|((uint32_t)lb[3]<<24);
        if(l>1000000) return "bad data";
        u128_t uv; u128_from_u64(&uv,l);
        u128_to_dec(&uv,num);
        if(dec_emit(d,num,strlen(num))!=0) return "too big";
        for(uint32_t i=0;i<l;i++){
            const char *er=dec_node(d,n->child);
            if(er) return er;
        }
        return NULL;
    }
    case T_OPT: {
        if(dec_take(d,tmp,1)!=0) return "bad data";
        if(tmp[0]==0){
            if(dec_emit(d,"none",4)!=0) return "too big";
            return NULL;
        }
        if(tmp[0]!=1) return "bad data";
        if(dec_emit(d,"some",4)!=0) return "too big";
        return dec_node(d,n->child);
    }
    case T_ARR:
        for(int i=0;i<n->width;i++){
            const char *er=dec_node(d,n->child);
            if(er) return er;
        }
        return NULL;
    case T_TUP:
        return dec_list(d,n->child);
    case T_ENUM: {
        if(dec_take(d,tmp,1)!=0) return "bad data";
        int vh=n->child;
        for(int i=0;i<tmp[0];i++){ if(vh<0) return "bad data"; vh=pool[vh].next; }
        if(vh<0||tmp[0]>=n->width) return "bad data";
        u128_t uv; u128_from_u64(&uv,tmp[0]);
        u128_to_dec(&uv,num);
        if(dec_emit(d,num,strlen(num))!=0) return "too big";
        return dec_list(d,pool[vh].child);
    }
    }
    return "bad data";
}

const char *borsh_dec(const char *schema, const uint8_t *in, size_t inlen,
                      char *out, size_t cap){
    int t=parse_schema(schema);
    if(t<0) return "unsupported type";
    dec_t d={in,inlen,0,out,cap,0,0};
    const char *er=dec_node(&d,t);
    if(er) return er;
    if(d.pos!=d.inlen) return "bad data";
    if(d.len+1>cap) return "too big";
    d.out[d.len]=0;
    return NULL;
}
