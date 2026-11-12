/* Bursar-2B bridge image. The 9B all-chains image is unchanged.
   Kept commands: amount, ui, intents dec, 1click check.
   Spill: a non-empty eth_in is the command. @file bytes are in file_buf. */
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include "rt.h"
#include "nops.h"

#define TEXT ((const volatile unsigned char *)0x8000)
#define ROWS 80
enum { TOOL_RESPONSE = 256 };

#ifdef HOST_FUZZ
char eth_in[2048];
char file_buf[4096];
#else
char eth_in[2048] __attribute__((section(".ethin")));
char file_buf[4096] __attribute__((section(".filebuf")));
#endif

combi_scratch_t combi_scratch;
static char call_buf[1280];

void put(int c){ rv_ecall2(1,c,0,0); }
void put_str(const char *s){ while(*s) put(*s++); }
void put_hex_byte(uint8_t b){ const char *h="0123456789abcdef"; put(h[b>>4]); put(h[b&0xF]); }

int hex_nibble(char c){
    if(c>='0'&&c<='9') return c-'0';
    if(c>='a'&&c<='f') return c-'a'+10;
    if(c>='A'&&c<='F') return c-'A'+10;
    return -1;
}

const char *file_arg(const char *tok){
    if(!tok || tok[0]!='@' || !tok[1]) return NULL;
    const char *want=tok+1;
    size_t off=0;
    while(off<4096 && file_buf[off]){
        size_t nl=0;
        while(off+nl<4096 && file_buf[off+nl]) nl++;
        if(off+nl>=4096) return NULL;
        size_t ho=off+nl+1;
        if(ho>=4096) return NULL;
        size_t hl=0;
        while(ho+hl<4096 && file_buf[ho+hl]) hl++;
        if(ho+hl>=4096) return NULL;
        if(strcmp(file_buf+off,want)==0) return file_buf+ho;
        off=ho+hl+1;
    }
    return NULL;
}

static int gather_call(void){
    int n=0, i;
    for(i=1;i<=ROWS;i++){
        const volatile unsigned char *r=TEXT+16*i;
        int c=r[0];
        if(!c) break;
        for(int k=0;k<16 && c; c= ++k<16 ? r[k]:0){
            if(n < (int)sizeof(call_buf)-1) call_buf[n++]=(char)c;
        }
    }
    call_buf[n]=0;
    if(i>ROWS && !strstr(call_buf,"</parameter>")) return -2;
    if(n==0) return -1;
    return n;
}

static int extract_param(const char *src, const char *param, char *out, size_t cap){
    char open[64]; snprintf(open,sizeof(open),"<parameter=%s>",param);
    const char *p=strstr(src, open);
    if(!p) return -1;
    const char *v = strchr(p, '>');
    if(!v) return -1;
    v++;
    if(*v=='\n') v++;
    const char *e = strstr(v, "</parameter>");
    if(!e) return -1;
    size_t len = e - v;
    while(len>0 && (v[len-1]=='\n' || v[len-1]=='\r')) len--;
    if(len >= cap) len=cap-1;
    memcpy(out, v, len); out[len]=0;
    return 0;
}

static void handle_cmd(char *line){
    while(isspace((unsigned char)*line)) line++;
    char *end=line;
    while(*end && !isspace((unsigned char)*end)) end++;
    char cmd[32];
    size_t n=end-line;
    if(n>=sizeof(cmd)) n=sizeof(cmd)-1;
    memcpy(cmd,line,n); cmd[n]=0;
    if(*end) end++;
    handle_near_cmd(cmd, end);
}

void bursar_exec(char *line){
    handle_cmd(line);
}

#ifndef BURSAR_NO_MAIN
int main(void){
    for(;;){
        rv_ecall2(93,0,0,0);
        int spilled=eth_in[0]!=0;
        int n=spilled?0:gather_call();
        put('\n');
        put(TOOL_RESPONSE);
        put('\n');
        if(spilled){
            handle_cmd(eth_in);
            eth_in[0]=0;
        } else if(n<0){
            if(n==-2) put_str("error (too long)\n");
            else put_str("error\n");
        } else if(extract_param(call_buf,"cmd",eth_in,sizeof(eth_in))==0){
            handle_cmd(eth_in);
            eth_in[0]=0;
        } else {
            put_str("error\n");
        }
        put('\n');
        put(257); /* TOOL_RESPONSE_END */
        put('\n');
    }
}
#endif
