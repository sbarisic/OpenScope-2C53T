#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// The transport can split a line anywhere or deliver multiple lines at
// once. An invalid byte discards the entire line, including its suffix.
typedef struct {
    char text[64];
    unsigned used, last;
} gpu_line;
enum line_state { MORE, COMPLETE, INVALID };

static enum line_state feed_line(gpu_line *line,uint8_t ch,unsigned now)
{
    if (line->used && now-line->last>1000) line->used=sizeof line->text;
    line->last=now;
    if (ch=='\r' || ch=='\n') {
        unsigned n=line->used;
        line->used=0;
        if (n>=sizeof line->text) return INVALID;
        line->text[n]=0;
        return n?COMPLETE:MORE;
    }
    if (ch<32 || ch>126) line->used=sizeof line->text;
    else if (line->used<sizeof line->text) line->text[line->used++]=(char)ch;
    return MORE;
}

// All decimal console parameters are bounded by a full panel's pixel
// count. Reject signs, omitted fields, extra tokens and wrapped values.
static bool parameters(const char *s,const char *prefix,unsigned count,unsigned *out)
{
    size_t n=strlen(prefix);
    if (strncmp(s,prefix,n)) return false;
    s+=n;
    for (unsigned i=0;i<count;i++) {
        if (*s++!=' ' || *s<'0' || *s>'9') return false;
        unsigned v=0;
        do {
            v=v*10+(*s++-'0');
            if (v>76800) return false;
        } while (*s>='0' && *s<='9');
        out[i]=v;
    }
    return !*s;
}
