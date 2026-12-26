#pragma once
#include <stdbool.h>
#include <string.h>

/* No key injection or flash writes. Resident builds can restart from Home. */
typedef enum {
    R_INVALID, R_STATUS, R_SCREEN, R_BINS, R_IQ, R_BASEBAND,
    R_HOME, R_SPECTRUM, R_AM, R_CLOCK, R_SCAN, R_SETTINGS, R_FM,
    R_TUNE, R_SPAN, R_RANGE, R_VOLUME, R_FILTER, R_SNAP, R_CURSOR, R_ZOOM, R_DIAL, R_PICK, R_SEEK, R_TRACE, R_RETURN, R_SYMBOLS, R_HISTORY, R_PROFILE, R_AUDIO
} radio_op;

static inline radio_op parse_request(const char *line,unsigned *value)
{
    static const char *const simple[]={"status","screen","bins","iq","baseband",
        "view home","view spectrum","view am","view clock","view scan","view settings","view fm"};
    static const struct {const char *key; unsigned min,max;} options[]={
        {"tune ",1,6249999},{"span ",2000,50000},{"range ",0,9},
        {"volume ",0,10},{"filter ",0,2},{"snap ",0,1},
        {"cursor ",1,6249999},{"zoom ",0,7},{"dial ",87500,108000}
    };
    *value=0;
    if(!strcmp(line,"version")||!strcmp(line,"fwstat")||!strcmp(line,"sdr"))
        return R_STATUS;
    if(strncmp(line,"sdr ",4)) return R_INVALID;
    line+=4;
#ifdef RESIDENT
    if(!strcmp(line,"return confirm")) return R_RETURN;
#endif
    if(!strcmp(line,"audio")) return R_AUDIO;
    if(!strcmp(line,"profile")) return R_PROFILE;
    if(!strcmp(line,"history")) return R_HISTORY;
    if(!strcmp(line,"symbols")) return R_SYMBOLS;
    if(!strcmp(line,"trace")) return R_TRACE;
    if(!strcmp(line,"seek")) return R_SEEK;
    if(!strcmp(line,"pick")) return R_PICK;
    for(unsigned i=0;i<sizeof simple/sizeof *simple;i++)
        if(!strcmp(line,simple[i])) return (radio_op)(R_STATUS+i);
    for(unsigned i=0;i<sizeof options/sizeof *options;i++) {
        const char *key=options[i].key;
        if(strncmp(line,key,strlen(key))) continue;
        const char *p=line+strlen(key);
        if(!*p) return R_INVALID;
        unsigned n=0;
        for(;*p;p++) {
            if(*p<'0'||*p>'9'||n>624999) return R_INVALID;
            n=n*10+(*p-'0');
        }
        if(n<options[i].min||n>options[i].max) return R_INVALID;
        radio_op op=(radio_op)(R_TUNE+i);
        if(op==R_SPAN && n!=2000 && n!=10000 && n!=50000) return R_INVALID;
        *value=n;
        return op;
    }
    return R_INVALID;
}
