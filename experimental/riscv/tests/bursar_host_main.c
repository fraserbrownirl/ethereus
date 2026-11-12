/* One slim-firmware command. argv[1] is the line. Later args are
   file-buffer pairs: name, text. The text is stored as the firmware
   reads it (quote files are hex; a spilled account is the account). */
#include <stdio.h>
#include <string.h>

char host_out[1 << 20];
size_t host_out_len;

extern char file_buf[];
void bursar_exec(char *line);

static int store(const char *name, const char *text, size_t *at){
    size_t nl = strlen(name), tl = strlen(text);
    if(*at + nl + tl + 3 > 4096) return -1;
    memcpy(file_buf + *at, name, nl);
    *at += nl + 1;
    memcpy(file_buf + *at, text, tl);
    *at += tl + 1;
    file_buf[*at] = 0;
    return 0;
}

int main(int argc, char **argv){
    if(argc < 2) return 2;
    size_t at = 0;
    for(int i = 2; i + 1 < argc; i += 2){
        if(store(argv[i], argv[i + 1], &at)) return 3;
    }
    char line[2048];
    strncpy(line, argv[1], sizeof(line) - 1);
    line[sizeof(line) - 1] = 0;
    bursar_exec(line);
    fwrite(host_out, 1, host_out_len, stdout);
    return 0;
}
