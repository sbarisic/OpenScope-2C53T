/* Host tests. fixtures/can_wire.txt holds output bits, not generator code.
 * Independent source: Pierre Molinaro, canfd-plugin-for-saleae-logic-analyzer
 * e74bb6b4, CANFrameBitsGenerator and CANFDFrameBitsGenerator. Each row
 * uses bytes i*39, ACK dominant, ESI dominant, all DLCs in increasing order.
 * 0/1 = nominal, 2/3 = data. BRS and CRC delimiter straddle both rates. */
#include "can_monitor.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static cm_session s;
static unsigned char packed[300000];
static const unsigned period[]={0,20000,10000,6000,4000,2400,2000,1600,800,400,200};
static unsigned emitted;
static cr_frame latest;

static void receive(void *user,const cr_frame *m)
{
    (void)user;
    latest=*m;
    emitted++;
}

/* Shift each boundary by an absolute clock error and deterministic edge jitter
 * in 1/16-sample units. No drift accumulates from integer rounding. */
static int ppm, jitter;
static unsigned edge(unsigned t, unsigned j)
{
    return t + (int)((int64_t)t*ppm/1000000) + ((j&1) ? jitter:-jitter);
}

static size_t render(const char *bits,unsigned baud,unsigned data,unsigned phase,unsigned reps)
{
    unsigned slow=period[baud], fast=200/data;
    unsigned t=slow*12+phase;
    size_t n=strlen(bits);
    memset(packed,255,sizeof packed);
    while (reps--) for (size_t j=0;j<n;j++) {
        unsigned b=bits[j]-'0';
        unsigned len=b<2 ? slow:fast;
        if (j && b>=2 && bits[j-1]<'2') len=(4*slow+fast)/5;
        if (j && b<2 && bits[j-1]>='2') len=(4*fast+slow)/5;
        unsigned a=edge(t,j), z=edge(t+len,j+1);
        assert(z<sizeof packed*128 && a<z);
        if (!(b&1))
            for (unsigned k=(a+15)/16;k<(z+15)/16;k++)
                packed[k/8]&=~(128>>(k%8));
        t+=len;
    }
    return (edge(t,0)+2*jitter)/128+2;
}

static void vectors(const char *file)
{
    char bits[900];
    FILE *f=fopen(file,"r");
    assert(f);
    unsigned row=0, tests=0, drift=0;
    while (fgets(bits,sizeof bits,f)) {
        bits[strcspn(bits,"\r\n")]=0;
        unsigned ext=row>=50, code=row%50;
        bool fd=code>=18, brs=code>=34, rtr=code>=9 && !fd;
        unsigned dlc=fd ? (code-18)%16:code%9;
        unsigned lengths[]={0,1,2,3,4,5,6,7,8,12,16,20,24,32,48,64};
        for (unsigned rate=1;rate<=10;rate++)
        for (unsigned speed=brs ? 1:2;speed<=2;speed++)
        for (unsigned phase=0;phase<16;phase++) {
            size_t len=render(bits,rate,speed,phase,2);
            cr_init(&s.rx,0,0,0,receive,NULL);
            emitted=0;
            /* Change span boundaries independently of bit and block alignment. */
            for (size_t i=0;i<len;) {
                size_t batch=1+((i*73+phase)%512);
                if (batch>len-i) batch=len-i;
                cr_feed(&s.rx,packed+i,batch);
                i+=batch;
            }
            assert(emitted==2 && s.rx.rate==rate);
            assert(s.rx.pending.ticks==(period[rate]*12+phase+15)/16);
            assert(latest.id==(ext ? 0x18da1234:0x280));
            assert(latest.flags==(CR_ACK|ext|(fd?CR_FD:0)|(brs?CR_BRS:0)|(rtr?CR_RTR:0)));
            assert(latest.dlc==dlc && latest.len==(rtr ? 0:lengths[dlc]));
            assert(s.rx.confirmed_fd==(brs ? speed:0));
            for (unsigned j=0;j<latest.len;j++) assert(latest.data[j]==(uint8_t)(39*j));
            tests++;
        }
        /* Verify manual mode and recovery. No truncated record may leak
         * across a missing bank, even if its tail has the right CRC. */
        for (int sign=-1;sign<=1;sign+=2) for (unsigned phase=0;phase<16;phase++) {
            ppm=sign*1000;
            jitter=2;
            size_t n=render(bits,9,2,phase,1);
            cr_init(&s.rx,9,2,80,receive,NULL);
            emitted=0;
            cr_feed(&s.rx,packed,n);
            drift+=emitted;
            assert(emitted<=1);
        }
        ppm=jitter=0;
        /* Corrupt a late CRC bit, then feed a fresh intact frame. */
        size_t len=render(bits,9,2,0,1);
        cr_init(&s.rx,9,2,80,receive,NULL);
        emitted=0;
        cr_feed(&s.rx,packed,len/2);
        cr_gap(&s.rx,1);
        cr_feed(&s.rx,packed+len/2,len-len/2);
        assert(!emitted && s.rx.errors[CR_GAP]==1);
        cr_feed(&s.rx,packed,len);
        assert(emitted==1 && latest.epoch==1);
        emitted=0;
        unsigned j=strlen(bits)-14;
        bits[j]^=1;
        len=render(bits,9,2,0,1);
        cr_feed(&s.rx,packed,len);
        assert(!emitted);
        bits[j]^=1;
        len=render(bits,9,2,0,1);
        cr_feed(&s.rx,packed,len);
        assert(emitted==1);
        row++;
    }
    fclose(f);
    assert(row==100);
    printf("500k/2M +/-1000 ppm, edge jitter +/-10 ns: %u/3200, %u gap recoveries\n",drift,row);
    assert(drift==3200);
    printf("CAN reference cases: %u, corrupt/recovery pairs: %u\n",tests,row);
}

static void bank(uint16_t tag)
{
    uint8_t data[520]={0,0xc3,0x31,0xd3,tag,tag>>8};
    memset(data+8,255,512);
    assert(cr_bank(&s.rx,data));
}

static void mixed(const char *file)
{
    FILE *f=fopen(file,"r");
    char bits[900];
    assert(f);
    cr_init(&s.rx,0,0,0,receive,NULL);
    emitted=0;
    for (unsigned i=0;i<100;i++) {
        assert(fgets(bits,sizeof bits,f));
        bits[strcspn(bits,"\r\n")]=0;
        size_t n=render(bits,9,2,0,1);
        cr_feed(&s.rx,packed,n);
        assert(emitted==(i ? i+1:0));
        assert(s.rx.confirmed_fd==(i>=35 ? 2:0));
    }
    fclose(f);
    memset(packed,255,10000);
    cr_feed(&s.rx,packed,10000);
    assert(s.rx.rate==9);
    memset(packed,0x55,512);
    cr_feed(&s.rx,packed,512);
    assert(!s.rx.rate && emitted==100);
    size_t n=render(bits,8,1,0,2);
    cr_feed(&s.rx,packed,n);
    assert(s.rx.rate==8 && s.rx.confirmed_fd==1 && emitted==102);
}

static void noise(void)
{
    uint8_t sample[520]={0};
    cr_init(&s.rx,0,0,80,receive,NULL);
    emitted=0;
    for (unsigned pat=0;pat<=255;pat+=85) {
        memset(sample,pat,sizeof sample);
        for (int i=0;i<32;i++) cr_feed(&s.rx,sample,512);
    }
    unsigned rng=123;
    for (unsigned n=0;n<128;n++) {
        memset(sample,255,128);
        for (unsigned i=128;i<512;i++) {
            rng=rng*1664525u+1013904223u;
            sample[i]=rng>>24;
        }
        cr_feed(&s.rx,sample,512);
    }
    assert(!emitted && !s.rx.rate && !s.rx.candidate);
    assert(!cr_bank(&s.rx,sample) && s.rx.errors[CR_GAP]==1);
    /* Unbroken dominant bits after a qualified idle violate stuffing. */
    cr_init(&s.rx,9,0,80,receive,NULL);
    memset(sample,255,512);
    cr_feed(&s.rx,sample,512);
    memset(sample,0,512);
    cr_feed(&s.rx,sample,512);
    assert(s.rx.errors[CR_STUFF]==1 && !emitted);
}

static void session(void)
{
    cm_start(&s);
    bank(65535); bank(0); bank(3);
    assert(s.rx.missed==8192 && s.rx.errors[CR_GAP]==1 && !s.total);
    assert(s.rx.ticks==4096*5);
    cm_rule q;
    assert(!cm_parse(&q,"800") && !cm_parse(&q,"1234") && !cm_parse(&q,"20XXXXXX"));
    assert(!cm_parse(&q,"0YG") && cm_parse(&q,"XXX"));
    assert(cm_parse(&s.filter[CM_DISPLAY].rule[0],"18DAXXXX"));
    s.filter[CM_DISPLAY].n=1;
    assert(cm_parse(&s.filter[CM_CAPTURE].rule[0],"28X"));
    assert(cm_parse(&s.filter[CM_CAPTURE].rule[1],"123"));
    s.filter[CM_CAPTURE].n=2;
    cr_frame m={.id=0x18da5678,.flags=CR_EXT|CR_FD,.len=64};
    assert(cm_match(s.filter,&m));
    cm_store(&s,&m);
    assert(!s.retained && s.rows==1 && s.fd==1 && s.filtered==1);
    m.id=0x280;
    cm_store(&s,&m);
    assert(!s.retained);
    m.flags=CR_FD;
    assert(!cm_match(s.filter,&m));
    cm_store(&s,&m);
    assert(s.rows==3 && s.retained==1);
    cm_watch(&s,2);
    for (unsigned i=0;i<1000;i++) {
        m.ticks+=1000;
        m.data[63]^=4;
        cm_store(&s,&m);
    }
    assert(s.live[2].changed==(UINT64_C(1)<<63) && s.selected_change[63]==4);
    assert(s.retained==512 && !cm_back(&s,512) && cm_back(&s,511)->ticks==489000);
    cm_resume(&s);
    assert(s.retained==512 && !s.live[2].interval && s.rx.errors[CR_GAP]==1);
    for (unsigned i=0;i<600;i++) { m.id=i; cm_store(&s,&m); }
    assert(s.rows==256 && s.untracked && cm_back(&s,0)->id==0x123);
    printf("Session: %zu bytes, filters, rollover, gap and capacity OK\n",sizeof s);
}

/* Build wire timing afresh from a classic 11-bit candump record. The
 * original log contains byte payloads, not observed CRCs or bit times. */
static void replay(const char *file)
{
    FILE *f=fopen(file,"r");
    assert(f);
    char line[256];
    unsigned frames=0;
    cr_init(&s.rx,9,0,80,receive,NULL);
    emitted=0;
    while (fgets(line,sizeof line,f)) {
        char *sep=strchr(line,'#');
        assert(sep && sep>=line+3);
        unsigned id=strtoul(sep-3,NULL,16), n=strcspn(sep+1,"\r\n")/2;
        assert(id<2048 && n<=8);
        uint8_t bytes[8],wire[160];
        for (unsigned j=0;j<n;j++)
            assert(sscanf(sep+1+j*2,"%2hhx",bytes+j)==1);
        unsigned crc=0, size=0, prev=1, run=0;
        for (unsigned j=0;j<19+n*8+15;j++) {
            unsigned bit;
            if (j<19) bit=(((id<<7)|n)>>(18-j))&1;
            else if (j<19+n*8) bit=(bytes[(j-19)/8]>>(7-(j-19)%8))&1;
            else bit=(crc>>(33+n*8-j))&1;
            if (j<19+n*8) {
                unsigned top=(crc>>14)^bit;
                crc=(crc<<1)&32767;
                if (top) crc^=0x4599;
            }
            wire[size++]=bit;
            run=prev==bit ? run+1:1;
            prev=bit;
            if (run==5) { prev^=1; wire[size++]=prev; run=1; }
        }
        wire[size++]=1;
        wire[size++]=0;
        unsigned at=300;
        memset(packed,255,620);
        for (unsigned j=0;j<size;j++,at+=25) {
            if (!wire[j]) for (unsigned k=at;k<at+25;k++) packed[k/8]&=~(128>>(k%8));
        }
        cr_feed(&s.rx,packed,(at+300+7)/8);
        frames++;
        assert(emitted==frames && latest.id==id && latest.len==n && !memcmp(latest.data,bytes,n));
    }
    fclose(f);
    printf("Classical CAN payload replay: %u frames OK\n",frames);
}
int main(int argc,char **argv)
{
    assert(argc>=2);
    vectors(argv[1]);
    mixed(argv[1]);
    noise();
    session();
    if (argc>2) replay(argv[2]);
    return 0;
}
