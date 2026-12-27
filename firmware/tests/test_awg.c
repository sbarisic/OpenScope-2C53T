#include "awg_store.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

static unsigned char flash[2*FWL_SLOT_SPAN],saved[sizeof flash];
static int limit;
bool read_bytes(uint32_t a,void *buf,unsigned n)
{
    assert(fw_slot_contains(a,n));
    memcpy(buf,flash+a-FWL_SLOT_A,n);
    return true;
}
bool aw_flash_change(uint32_t a,const void *v,unsigned n)
{
    assert(fw_slot_contains(a,n) && a%FWL_SLOT_SPAN>=FWL_SLOT_SPAN-AW_BANK);
    uint8_t *d=flash+a-FWL_SLOT_A;
    if (!v) {
        if (!limit--) return false;
        assert(!(a%4096) && n==4096);
        memset(d,255,n);
    } else for (unsigned i=0;i<n;i++) {
        if (!(i%256) && !limit--) return false;
        assert((d[i]&((uint8_t*)v)[i])==((uint8_t*)v)[i]);
        d[i]&=((uint8_t*)v)[i];
    }
    return true;
}

static void storage(void)
{
    aw_program p,q;
    aw_default(&p);
    unsigned used;
    char name[AW_NAME]="Trapezoid";
    memset(flash,255,sizeof flash);
    limit=20000;
    flash[FWL_SLOT_SPAN-1]=1;
    assert(aw_store(AW_SAVE,0,&p,name,&used));
    assert(limit==20000);
    flash[FWL_SLOT_SPAN-1]=255;
    assert(!aw_store(AW_SAVE,3,&p,name,&used));
    assert(!aw_store(AW_SAVE,0,&p,name,&used));
    assert(used==2);
    memcpy(saved,flash,sizeof flash);
    p.step[0].length=99;
    for (int i=0;i<80;i++) {
        memcpy(flash,saved,sizeof flash);
        limit=i;
        bool ok=!aw_store(AW_SAVE,0,&p,name,&used);
        assert(!aw_store(AW_LOAD,0,&q,name,&used));
        assert(q.step[0].length==(ok?99:20));
        assert(!aw_store(AW_LOAD,3,&q,name,&used) && q.step[0].length==20);
        if (ok) break;
    }
    limit=20000;
    strcpy(name,"Ramp");
    assert(!aw_store(AW_RENAME,0,&p,name,&used));
    assert(!aw_store(AW_DELETE,3,&p,name,&used) && used==1);
    assert(!aw_store(AW_LOAD,0,&q,name,&used) && !strcmp(name,"Ramp"));
    assert(aw_store(AW_LOAD,3,&q,name,&used));
    for (int i=1;i<16;i++) {
        strcpy(name,"Wave");
        assert(!aw_store(AW_SAVE,i,&p,name,&used));
    }
    assert(used==16);
    assert(aw_store(AW_SAVE,16,&p,name,&used));
}

int main(void)
{
    aw_program p;
    aw_cursor c;
    unsigned bad;
    uint16_t y[1100],z[1100];
    aw_default(&p);
    aw_step *s=p.step;
    s->vpp=3300;
    assert(!aw_compile(&p,&bad) && aw_table(&p)==250);
    s->mhz=100000000;
    assert(!aw_validate(&p,&bad) && aw_table(&p)==5);
    aw_begin(&p,&c); aw_fill(&p,&c,y,10);
    assert(!memcmp(y,y+5,5*sizeof *y));
    p.rate=1; s->mhz=1000001;
    assert(aw_validate(&p,&bad) && !aw_table(&p));
    p.rate=0; s->mhz=1000000;
    assert(!aw_validate(&p,&bad));
    aw_begin(&p,&c); aw_fill(&p,&c,y,1000);
    for (unsigned i=0;i<1000;i++)
        assert(fabs(y[i]-2047.5*(1+sin(i*2*M_PI/250)))<5);
    for (unsigned shape=0;shape<8;shape++) {
        s->wave=shape;
        s->mhz=1234567;
        assert(!aw_compile(&p,&bad));
        aw_begin(&p,&c); aw_fill(&p,&c,y,1024);
        aw_begin(&p,&c);
        for (int i=0;i<8;i++) aw_fill(&p,&c,z+128*i,128);
        assert(!memcmp(y,z,2048));
        for (unsigned i=0;i<1024;i++) assert(y[i]<=4095);
    }
    s->wave=6; p.rate=2; s->mhz=100000000; s->duty=5;
    assert(!aw_compile(&p,&bad) && (s->warnings&AW_DUTY));
    aw_begin(&p,&c); aw_fill(&p,&c,y,100);
    unsigned high=0;
    for (int i=0;i<100;i++) high+=y[i]>0;
    assert(high==10);
    p.mode=AW_BURST; s->phase=77;
    unsigned counts[]={1,2,127,128,129,255,256,257};
    s->mhz=500000000; s->duty=50;
    for (unsigned i=0;i<8;i++) {
        s->length=counts[i]; assert(!aw_compile(&p,&bad));
        aw_begin(&p,&c); aw_fill(&p,&c,y,2*counts[i]-1); assert(!c.done);
        aw_fill(&p,&c,z,2); assert(c.done && !z[1]);
    }
    s->mid=100; assert(aw_compile(&p,&bad));
    aw_default(&p); p.mode=AW_SEQUENCE; s->timed=1; s->length=1;
    s->delay_ms=1; p.count=2; p.step[1]=p.step[0];
    assert(aw_custom(&p,0)==0);
    p.step[1]=p.step[0]; assert(aw_custom(&p,1)==1);
    p.shape[1].p[1].y=5; assert(p.shape[0].p[1].y==4095);
    assert(!aw_compile(&p,&bad));
    aw_begin(&p,&c); aw_fill(&p,&c,y,999); assert(!c.done && c.index==1);
    aw_fill(&p,&c,y,1); assert(c.done);
    aw_remove(&p,0); assert(p.count==1 && p.step[0].wave==9);
    p.shape[1].p[1].x=0; assert(aw_compile(&p,&bad));
    storage();
    printf("PASS AWG program %zu cursor %zu\n",sizeof p,sizeof c);
}
