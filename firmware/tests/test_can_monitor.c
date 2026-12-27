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
bool reference_bank(cr_rx *,const uint8_t *);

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

/* Independent v2 encoder for the same captured decisions. */
static void replay_banks(size_t len,cr_rx *reference)
{
    uint8_t bank[520]={0,0xc3,0x31,0xd3};
    for (unsigned offset=0;offset<len;offset+=512) {
        bank[4]=offset/512;
        bank[5]=offset/131072;
        unsigned n=0,run=0,last=0;
        for (unsigned j=0;j<4096 && n<512;j++) {
            unsigned v=(packed[offset+j/8]>>(7-j%8))&1;
            if (run && (last!=v || run==128)) {
                bank[8+n++]=(last<<7)|(run-1);
                run=0;
            }
            last=v;
            run++;
        }
        if (n<512) bank[8+n++]=(last<<7)|(run-1);
        if (n==512) {
            bank[6]=bank[7]=0;
            memcpy(bank+8,packed+offset,512);
        } else {
            bank[6]=2|((n>>8)<<2);
            bank[7]=n;
        }
        assert(cr_bank(&s.rx,bank));
        if (reference) {
            assert(reference_bank(reference,bank));
            assert(!memcmp(&s.rx,reference,sizeof s.rx));
        }
    }
}

static FILE *fixture(const char *file,const char *name)
{
    const char *leaf=file;
    for (const char *p=file;*p;p++) if (*p=='/' || *p=='\\') leaf=p+1;
    size_t dir=leaf-file;
    char *path=malloc(dir+strlen(name)+1);
    assert(path);
    memcpy(path,file,dir);
    strcpy(path+dir,name);
    FILE *f=fopen(path,"r");
    free(path);
    assert(f);
    return f;
}

/* Saturate packed banks with 2 Mbit/s ISO FD data. The two stuffed
 * wire fixtures use ID 280, BRS, ESI dominant, DLC F and 64 copies
 * of 55 or AA, followed by SBC, CRC-21, ACK, EOF and intermission. */
static void dense_cases(const char *file)
{
    FILE *f=fixture(file,"can_dense.txt");
    char wire[2][640];
    for (unsigned i=0;i<2;i++) {
        assert(fgets(wire[i],sizeof wire[i],f));
        wire[i][strcspn(wire[i],"\r\n")]=0;
    }
    fclose(f);
    unsigned seed=1;
    cr_rx ref;
    for (unsigned trial=0;trial<2048;trial++) {
        unsigned rate=(trial&1) ? 9:10;
        unsigned point=60+(trial/2)%31;
        ppm=trial<128 ? 0:(int)(trial%2001)-1000;
        jitter=trial%3;
        size_t len=render(wire[(trial/4)%2],rate,2,(trial*997)&8191,6);
        if (trial>=128) {
            for (unsigned k=0;k<8;k++) {
                seed=1664525u*seed+1013904223u;
                unsigned pos=seed%len;
                if (trial&8) packed[pos]^=1u<<((seed>>19)&7);
                else packed[pos]=(uint8_t)(seed>>16);
            }
        }
        unsigned manual=trial&16 ? rate:0, data=trial&32 ? 2:0;
        cr_init(&s.rx,manual,data,point,NULL,NULL);
        cr_init(&ref,manual,data,point,NULL,NULL);
        replay_banks(len,&ref);
    }
    ppm=jitter=0;
    for (unsigned v=0;v<2;v++) for (unsigned rate=9;rate<=10;rate++) {
        size_t len=render(wire[v],rate,2,7,6);
        emitted=0;
        cr_init(&s.rx,0,0,0,receive,NULL);
        replay_banks(len,NULL);
        assert(emitted==6 && latest.len==64 && latest.id==0x280);
        for (unsigned i=0;i<64;i++) assert(latest.data[i]==(v ? 0xaa:0x55));
    }
    puts("2048 packed FD timing and corruption trials matched");
}

/* Individual 4096-decision captures from the passive differential bench.
 * The USB console expands the original runs. Keep each bank independent
 * because a USB request takes longer than one capture period. */
static void bench_banks(const char *file)
{
    FILE *f=fixture(file,"can_bench.txt");
    char row[1100];
    unsigned count=0;
    while (fgets(row,sizeof row,f)) {
        unsigned id,flags;
        uint8_t expected[8];
        int pos;
        assert(sscanf(row,"%x %u %n",&id,&flags,&pos)==2);
        for (unsigned j=0;j<8;j++,pos+=2)
            assert(sscanf(row+pos,"%2hhx",expected+j)==1);
        assert(row[pos++]==' ' && strcspn(row+pos,"\r\n")==1024);
        for (unsigned j=0;j<512;j++,pos+=2)
            assert(sscanf(row+pos,"%2hhx",packed+j)==1);
        cr_init(&s.rx,10,0,80,receive,NULL);
        emitted=0;
        cr_feed(&s.rx,packed,512);
        assert(emitted && latest.id==id && latest.flags==flags && latest.len==8);
        assert(!memcmp(latest.data,expected,8));
        unsigned frames=emitted;
        cr_frame last=latest;
        cr_init(&s.rx,10,0,80,receive,NULL);
        emitted=0;
        replay_banks(512,NULL);
        assert(emitted==frames && !memcmp(&latest,&last,sizeof last));
        assert(s.rx.ticks==4096 && !s.rx.missed);
        count++;
    }
    fclose(f);
    assert(count==4);
    puts("Four 1 Mbit/s hardware banks matched packed and run decoding");
}

/* A single unacknowledged transmitter can be stopped partway through a
 * frame. Replace the untransmitted tail with recessive bus time, then send
 * the complete frame. A cut after the last dominant CRC/stuff bit is
 * indistinguishable from a complete transmission without an ACK. */
static cr_frame cut_frames[2];
static void cut_receive(void *user,const cr_frame *frame)
{
    (void)user;
    assert(emitted<2);
    cut_frames[emitted++]=*frame;
}

static void interrupted(const char *file)
{
    FILE *f=fopen(file,"r");
    assert(f);
    unsigned attempts=0, valid=0, crc=0, stuff=0, form=0;
    char bits[900], sequence[1820];
    while (fgets(bits,sizeof bits,f)) {
        size_t n=strcspn(bits,"\r\n");
        assert(n>12 && bits[n-12]=='0');
        bits[n]=0;
        size_t last=n-12;
        while (last && (bits[last-1]=='1' || bits[last-1]=='3')) last--;
        size_t full=render(bits,9,2,0,1);
        cr_init(&s.rx,9,2,80,receive,NULL);
        emitted=0;
        cr_feed(&s.rx,packed,full);
        assert(emitted==1 && (latest.flags & CR_ACK));
        for (size_t cut=1;cut<=n;cut++) {
            memcpy(sequence,bits,cut);
            memset(sequence+cut,'1',24);
            memcpy(sequence+cut+24,bits,n+1);
            size_t len=render(sequence,9,2,cut%16,1);
            emitted=0;
            cr_init(&s.rx,9,2,80,cut_receive,NULL);
            replay_banks(len,NULL);
            assert(emitted==1u+(cut>=last));
            for (unsigned i=0;i<emitted;i++) {
                cr_frame *got=cut_frames+i;
                unsigned flags=latest.flags;
                if (!i && emitted==2 && cut<=n-12) flags&=~CR_ACK;
                assert(got->flags==flags && got->id==latest.id);
                assert(got->len==latest.len && got->dlc==latest.dlc);
                assert(!memcmp(got->data,latest.data,got->len));
            }
            assert(!s.rx.errors[CR_GAP]);
            assert(s.rx.errors[CR_CRC]+s.rx.errors[CR_STUFF]+s.rx.errors[CR_FORM]
                   ==(unsigned)(cut<last));
            crc+=s.rx.errors[CR_CRC];
            stuff+=s.rx.errors[CR_STUFF];
            form+=s.rx.errors[CR_FORM];
            valid+=(cut>=last);
            attempts++;
        }
    }
    fclose(f);
    assert(attempts==15818 && valid==1494 && crc && stuff && form);
    printf("%u end positions, %u complete, %u CRC, %u stuffing, %u form\n",
           attempts,valid,crc,stuff,form);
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
        if (!fd && !rtr) {
            for (unsigned rate=CR_SW_NORMAL;rate<=CR_SW_FAST;rate++) {
                cm_start(&s);
                s.config.source=CM_SWCAN;
                cm_resume(&s);
                replay_banks(render(bits,rate,2,0,3),NULL);
                if (rate==4) assert(!s.total && !s.rx.rate); /* exclude 50 kbit/s */
                else {
                    cm_gm gm;
                    assert(s.total==3 && s.rx.rate==rate);
                    assert(cm_gm_id(cm_back(&s,0),&gm)==!!ext);
                }
            }
        }
        /* Auto acquires lock at the end of the second frame. Explicitly
         * exercise locked parsing from SOF, including malformed streams,
         * and compare the entire state after each encoded or packed bank. */
        for (unsigned speed=1;speed<=2;speed++)
        for (unsigned point=60;point<=90;point+=5) {
            unsigned rate=point&1 ? 9 : 10;
            size_t len=render(bits,rate,speed,point%16,3);
            cr_rx b;
            cr_init(&s.rx,rate,0,point,NULL,NULL);
            cr_init(&b,rate,0,point,NULL,NULL);
            size_t changed=len/3+(row*31+point)% (len/3);
            packed[changed]^=0x44;
            replay_banks(len,&b);
        }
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
            if (phase==0 || (rate>=9 && phase==15)) {
                cr_frame ref=latest;
                emitted=0;
                cr_init(&s.rx,0,0,0,receive,NULL);
                replay_banks(len,NULL);
                assert(emitted==2 && s.rx.rate==rate);
                assert(!memcmp(&ref,&latest,sizeof ref));
            }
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

static cr_frame reference[102];
static void collect(void *user,const cr_frame *frame)
{
    assert(emitted<102);
    if (user) reference[emitted]=*frame;
    else assert(!memcmp(reference+emitted,frame,sizeof *frame));
    emitted++;
}

static void mixed(const char *file,FILE *out)
{
    FILE *f=fopen(file,"r");
    char bits[900];
    assert(f);
    cr_init(&s.rx,0,0,0,collect,reference);
    emitted=0;
    for (unsigned i=0;i<100;i++) {
        assert(fgets(bits,sizeof bits,f));
        bits[strcspn(bits,"\r\n")]=0;
        size_t n=render(bits,9,2,0,1);
        if (out) assert(fwrite(packed,1,n,out)==n);
        cr_feed(&s.rx,packed,n);
        assert(emitted==(i ? i+1:0));
        assert(s.rx.confirmed_fd==(i>=35 ? 2:0));
    }
    fclose(f);
    size_t idle=10000+(512-(s.rx.ticks/8+10000)%512)%512;
    memset(packed,255,idle);
    if (out) assert(fwrite(packed,1,idle,out)==idle);
    cr_feed(&s.rx,packed,idle);
    assert(s.rx.rate==9);
    memset(packed,0x55,512);
    if (out) assert(fwrite(packed,1,512,out)==512);
    cr_feed(&s.rx,packed,512);
    assert(!s.rx.rate && emitted==100);
    size_t n=render(bits,8,1,0,2);
    n=(n+511)/512*512;
    if (out) assert(fwrite(packed,1,n,out)==n);
    cr_feed(&s.rx,packed,n);
    assert(s.rx.rate==8 && s.rx.confirmed_fd==1 && emitted==102);
}

static void spi_replay(const char *wire,const char *path,bool generate)
{
    FILE *f=fopen(path,generate ? "wb":"rb");
    assert(f);
    mixed(wire,generate ? f:NULL);
    if (!generate) {
        uint64_t ticks=s.rx.ticks;
        uint8_t packet[520];
        unsigned raw=0,runs=0;
        emitted=0;
        cr_init(&s.rx,0,0,0,collect,NULL);
        for (uint64_t t=0;t<ticks;t+=4096) {
            assert(fread(packet,1,sizeof packet,f)==sizeof packet);
            assert(cr_bank(&s.rx,packet));
            if (packet[6]&2) runs++; else raw++;
        }
        assert(fgetc(f)==EOF && feof(f) && raw && runs);
        assert(s.rx.ticks==ticks && !s.rx.missed && !s.rx.clipped);
        assert(s.rx.rate==8 && s.rx.confirmed_fd==1 && emitted==102);
        printf("Matched %u frames and timestamps through RTL (%u encoded, %u raw)\n",
               emitted,runs,raw);
    }
    assert(!fclose(f));
}

/* Vary start phase, including transitions at the last bit of a bank.
 * A one-tick impulse can create a run with no bit samples. Include
 * malformed constant runs crossing a byte and FD fixed-stuff boundaries. */
static void payload_cases(const char *file)
{
    FILE *f=fopen(file,"r");
    assert(f);
    unsigned seed=17, cases=0;
    char bits[900];
    while (fgets(bits,sizeof bits,f)) {
        bits[strcspn(bits,"\r\n")]=0;
        for (unsigned trial=0;trial<48;trial++) {
            unsigned rate=trial%3+8,speed=1+(trial/3)%2;
            unsigned point=trial&8 ? 0 : 60+trial%31;
            seed=1664525u*seed+1013904223u;
            size_t len=render(bits,rate,speed,seed&65535,3);
            cr_rx ref;
            unsigned fixed=trial%4 ? rate:0, data=trial&16 ? speed:0;
            cr_init(&s.rx,fixed,data,point,NULL,NULL);
            cr_init(&ref,fixed,data,point,NULL,NULL);
            if ((trial/6)%3!=1) {
                unsigned start=(period[rate]*12+(seed&65535))/128;
                for (unsigned k=0;k<4;k++) {
                    seed=1664525u*seed+1013904223u;
                    unsigned pos=start+seed%(len-start);
                    if ((trial/6)%3) packed[pos]^=1u<<((seed>>19)&7);
                    else memset(packed+pos,seed&256 ? 255:0,1+(seed>>16)%16);
                }
            }
            replay_banks(len,&ref);
            cases++;
        }
    }
    fclose(f);
    assert(cases==4800);
    puts("4800 payload, phase, stuffing and lock transitions matched the general parser");
}

static void noise(void)
{
    uint8_t bad[520]={0,0xc3,0x31,0xd3,0,0,2,32};
    memset(bad+8,255,31);
    assert(!cr_bank(&s.rx,bad) && !s.rx.tagged);
    bad[7]=33;
    bad[39]=255;
    assert(!cr_bank(&s.rx,bad) && !s.rx.tagged);
    cm_start(&s);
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
static void sw_replay(const char *file,const char *path,unsigned rate,bool generate)
{
    FILE *f=fopen(file,"r");
    char bits[900];
    assert(f && (rate==CR_SW_NORMAL || rate==CR_SW_FAST));
    for (unsigned i=0;i<=58;i++) assert(fgets(bits,sizeof bits,f));
    fclose(f);
    bits[strcspn(bits,"\r\n")]=0;
    size_t n=(render(bits,rate,2,0,3)+511)/512;
    f=fopen(path,generate ? "wb":"rb");
    assert(f);
    if (generate) assert(fwrite(packed,512,n,f)==n);
    else {
        cm_start(&s);
        s.config.source=CM_SWCAN;
        cm_resume(&s);
        uint8_t packet[520];
        for (size_t i=0;i<n;i++) {
            assert(fread(packet,1,sizeof packet,f)==sizeof packet);
            assert(cr_bank(&s.rx,packet));
        }
        assert(fgetc(f)==EOF && s.rx.wakes==1 && !s.rx.wake_high);
        assert(s.rx.rate==rate && !s.rx.missed && !s.rx.clipped && s.total==3);
        for (unsigned i=0;i<3;i++) {
            const cr_frame *m=cm_back(&s,i);
            cm_gm gm;
            assert(m && m->id==0x18da1234 && m->len==8 && cm_gm_id(m,&gm));
            assert(gm.priority==6 && gm.pid==0x6d0 && gm.reserved==0x12 && gm.source==0x34);
            for (unsigned j=0;j<8;j++) assert(m->data[j]==(uint8_t)(39*j));
        }
        printf("SWCAN RTL %u bps: 3 extended frames, 1 wake burst, GM fields OK\n",cr_baud[rate]);
    }
    fclose(f);
}

static void sw_banks(void)
{
    uint8_t bank[520]={0,0xc3,0x31,0xd3,0,0,CR_WAKE_BANK};
    memset(bank+8,255,512);
    cm_start(&s);
    assert(!cr_bank(&s.rx,bank) && !s.rx.wakes);
    s.config.source=CM_SWCAN;
    cm_resume(&s);
    assert(cr_bank(&s.rx,bank) && s.rx.wakes==1);
    bank[4]++;
    assert(cr_bank(&s.rx,bank) && s.rx.wakes==1);
    bank[4]++;
    bank[6]=0;
    assert(cr_bank(&s.rx,bank));
    bank[4]++;
    bank[6]=CR_WAKE_BANK|0x10;
    assert(!cr_bank(&s.rx,bank) && s.rx.wakes==1);
    bank[4]++;
    bank[6]=CR_WAKE_BANK;
    assert(cr_bank(&s.rx,bank) && s.rx.wakes==2);
    s.config.source=CM_DIFF;
    cm_resume(&s);
    assert(s.rx.wakes==2 && !s.rx.swcan && !cr_bank(&s.rx,bank));
}

int main(int argc,char **argv)
{
    assert(argc>=2);
    if (argc==5 && (!strcmp(argv[2],"--sw-wave") || !strcmp(argv[2],"--sw-spi"))) {
        sw_replay(argv[1],argv[3],atoi(argv[4]),!strcmp(argv[2],"--sw-wave"));
        return 0;
    }
    sw_banks();
    if (argc==4 && (!strcmp(argv[2],"--wave") || !strcmp(argv[2],"--spi"))) {
        spi_replay(argv[1],argv[3],!strcmp(argv[2],"--wave"));
        return 0;
    }
    vectors(argv[1]);
    interrupted(argv[1]);
    bench_banks(argv[1]);
    mixed(argv[1],NULL);
    payload_cases(argv[1]);
    dense_cases(argv[1]);
    noise();
    session();
    if (argc>2) replay(argv[2]);
    return 0;
}
