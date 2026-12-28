#include "console.h"
#include <assert.h>
#include <stdio.h>

static gpu_line line;
static enum line_state chunk(const char *s,unsigned now)
{
    enum line_state last=MORE;
    while (*s) {
        assert(last==MORE);
        last=feed_line(&line,(uint8_t)*s++,now);
    }
    return last;
}
int main(void)
{
    unsigned v[5];
    assert(parameters("run 14 0 7 35 76800","run",5,v));
    assert(v[0]==14 && !v[1] && v[2]==7 && v[3]==35 && v[4]==76800);
    assert(parameters("times 0","times",1,v) && !v[0]);
    const char *bad[]={"pad","pad 1","pad 1 ","pad 0 -7","pad +2 2","pad  2",
        "pad 6 400 extra","pad 0 1.5","pad 76801 0","pad 4294967300 100",
        "pads 2 0","pad 2 20x","pad 1 1 "," pad 2 2"};
    for (unsigned i=0;i<sizeof bad/sizeof bad[0];i++)
        assert(!parameters(bad[i],"pad",2,v));
    assert(chunk("pad 4 ",UINT32_MAX-10)==MORE);
    assert(chunk("200\r",12)==COMPLETE && !strcmp(line.text,"pad 4 200"));
    assert(chunk("\n",12)==MORE);
    assert(chunk("pa",40)==MORE && chunk("d 2 4\n",1041)==INVALID);
    assert(feed_line(&line,0,1100)==MORE && chunk("stop\n",1100)==INVALID);
    for (int i=0;i<63;i++) assert(feed_line(&line,'x',1110)==MORE);
    assert(chunk("\n",1111)==COMPLETE && strlen(line.text)==63);
    for (int i=0;i<500;i++) assert(feed_line(&line,'x',1120)==MORE);
    assert(chunk("fw cancel\n",1121)==INVALID);
    assert(chunk("status\n",1130)==COMPLETE && !strcmp(line.text,"status"));
    puts("PASS console fragmentation, tick wrap, framing, range and overflow checks");
}
