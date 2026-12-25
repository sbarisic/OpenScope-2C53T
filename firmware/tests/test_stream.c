#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "stream_wire.h"
#include "stream_pack.h"
#include "stream_binary.h"

uint32_t ticks;
static bool connected = true, pending, blocked;
static uint16_t tag;
static bool read_failure;
static bool predict, noisy, periodic;
static unsigned size, packets, short_packets;
static uint8_t bytes[STREAM_SLOTS * STREAM_BYTES + 32768];
static int stalled;
#ifdef STREAM_BITMAP
static unsigned entries, exits;
static bool image_fault;
bool stream_hw_image(bool streaming)
{
    assert(stream_active());
    if (streaming) entries++; else exits++;
    return !image_fault;
}
#endif
void stream_usb_stalled(void)
{
    stalled++;
}
bool stream_usb_online(void)
{
    return connected;
}
bool stream_usb_push(uint8_t *p, uint16_t n)
{
    if (blocked)
        return false;
    assert(n <= 64 && size + n <= sizeof bytes);
    packets++;
    if (n<64) short_packets++;
    memcpy(bytes + size, p, n);
    size += n;
    return true;
}
bool stream_hw_start(uint8_t r, uint8_t ac, uint8_t pattern, uint8_t divisor, uint8_t codecs)
{
    assert(divisor>=2 && divisor<=50); (void)codecs;
    assert(ac <= 1 && r == 3 && (!pattern || ac == 1));
    tag = 0;
    return true;
}
static uint16_t zero_q8;
uint16_t stream_hw_zero_q8(void) { return zero_q8; }
void stream_hw_stop(void)
{
    pending = false;
}
bool stream_hw_ready(void)
{
    return pending;
}
bool stream_hw_read(uint16_t *idx, uint8_t *samples, uint16_t *stored, bool codec, uint8_t *prediction)
{
    *stored=predict?129:512; *prediction=predict?1:0; (void)codec;
    assert(pending);
    pending = false;
    if (read_failure) return false;
    *idx = tag++;
    for (unsigned i = 0; i < 512; i++)
        samples[i] = (uint8_t)(i ^ *idx ^ (i >> 8));
    if (predict) {
        memset(samples,0,128);
        samples[0]=3; samples[128]=17;
        if (periodic) {
            /* Four wide levels, held two samples each. */
            *stored=384;
            memset(samples,0x33,128);
            for (int i=0;i<256;i++) samples[128+i]=(uint8_t)(12+60*(i&3));
        }
        if (noisy) {
            *stored=256;
            memset(samples,3,128);
            for (int i=0;i<128;i++) samples[128+i]=(uint8_t)(80+2*(i&1));
        }
    }
    return true;
}
static void pump(void)
{
    for (unsigned i = 0; i < STREAM_SLOTS*10 && !blocked; i++)
        stream_usb_irq();
}
static void request(uint8_t command, uint8_t *p, unsigned n)
{
    size = 0;
    stream_request(command, p, n);
    stream_poll();
    pump();
}
static void sample(void)
{
    size = 0;
    pending = true;
    stream_poll();
    pump();
}

static void test_moving(void)
{
    uint8_t input[512], scratch[512], packed[STR_PAIR_MAX+2];
    /* Every token size and initial half-byte alignment at the bank end. */
    static const unsigned cases[][3]={{1,4,1},{2,1,1},{3,1,1},{1,20,2},
                                     {1,21,3},{4,511,3},{5,20,5}};
    for (unsigned i=0;i<sizeof cases/sizeof cases[0];i++) {
        for (unsigned used=30;used<=36;used++) {
            memset(packed,0x55,sizeof packed);
            unsigned n=str_hop(packed+1,used,cases[i][0],cases[i][1],511,255,36);
            unsigned end=used+cases[i][2];
            assert(n==(end>36 ? 0 : end));
            assert(packed[0]==0x55 && packed[19]==0x55);
            if (n&1) assert((packed[1+n/2]&0xf0)==0);
            if (used&1) assert((packed[1+used/2]&15)==5);
        }
    }
    /* Sixteen moves 24 samples apart need 48 nibbles. Omitting the
     * all-zero or all-one parity plane makes the bank fit. */
    for (unsigned fill=0;fill<2;fill++) {
        memset(input,0,sizeof input);
        for (unsigned j=0;j<=16;j++) {
            input[j*6]=3;
            input[128+j]=100+fill+2*(j&1);
        }
        assert(!str_binary(input,145,scratch,packed+1,27));
        memset(packed,0x55,sizeof packed);
        assert(str_binary(input,145,scratch,packed+1,59)==35);
        assert(packed[0]==0x55 && packed[STR_PAIR_MAX+1]==0x55);
        assert(packed[1]==100+fill && packed[2]==0x81 && packed[3]==48+128*fill);
        for (unsigned i=4;i<12;i++) assert(!packed[i]);
    }
    for (unsigned n=1;n<=10;n++) {
        memset(input,0,sizeof input);
        input[0]=3; input[128]=17;
        for (unsigned i=1;i<=n;i++) {
            unsigned k=511*i/n;
            input[k/4]|=3u<<(2*(k&3));
            input[128+i]=(i&1)?255:0;
        }
        packed[0]=packed[STR_PAIR_MAX+1]=0x55;
        unsigned old=str_binary(input,129+n,scratch,packed+1,3);
        assert(old==0 || packed[2]<10 || packed[2]==0x80);
        unsigned len=str_binary(input,129+n,scratch,packed+1,11);
        assert(packed[0]==0x55 && packed[STR_PAIR_MAX+1]==0x55);
        if (n>6) { assert(len==0); continue; }
        assert(len==66+3*n && packed[1]==17 && packed[2]==0x20+3*n);
        for (unsigned i=1;i<=n;i++) {
            unsigned k=511*i/n;
            assert(!packed[64+3*i]);
            assert(packed[65+3*i]==(uint8_t)k);
            assert(packed[66+3*i]==((k>>8)|((i&1)?254:0)));
            assert(((packed[3+k/8]>>(k&7))&1)==(i&1));
        }
    }
}

static void test_repack(void)
{
    test_moving();
    uint8_t bytes[514], original[512], *p=bytes+1;
    bytes[0]=bytes[513]=0xae;
    for (int bits=2; bits<=4; bits+=2) {
        unsigned mask=(1u<<bits)-1;
        for (unsigned count=1; count<=448; count++) {
            memset(p,0xff,512);
            for (unsigned i=0; i<count; i++) {
                p[i/8]&=~(1u<<(i%8));
                p[64+i]=(uint8_t)(255-mask+((i*5)&mask));
            }
            memcpy(original,p,512);
            uint8_t prediction=0;
            unsigned n=str_repack(p,64+count,&prediction);
            if (!prediction) {
                assert(n==64+count && memcmp(p,original,n)==0);
                assert(count<=3 || count==448);
            } else {
                assert(n<64+count && !memcmp(p,original,64));
                unsigned width=prediction==4?2:4;
                for (unsigned i=0; i<count; i++) {
                    unsigned v=p[65+i*width/8] >> (i*width%8);
                    assert(p[64]+(v&((1u<<width)-1))==original[64+i]);
                }
            }
        }
    }
    for (unsigned changes=0; changes<=511; changes++) {
        memset(p,0,512);
        p[0]=3; p[128]=17;
        for (unsigned k=0;k<changes;k++) {
            unsigned i=1+k*71%511;
            p[i/4]|=(1+(k&1))<<(2*(i%4));
        }
        memcpy(original,p,129);
        uint8_t prediction=1;
        unsigned n=str_repack(p,129,&prediction);
        if (changes>504) {
            assert(n==129 && prediction==1 && !memcmp(p,original,129));
            continue;
        }
        assert(prediction==6 && n==65+(changes+7)/8 && p[64]==17 && !(p[0]&1));
        unsigned j=0;
        for (unsigned i=1;i<512;i++) {
            unsigned code=(original[i/4]>>(2*(i%4)))&3;
            if (p[i/8]&(1<<(i%8))) assert(!code);
            else { assert(code==1u+((p[65+j/8]>>(j%8))&1u)); j++; }
        }
        assert(j==changes);
    }
    assert(bytes[0]==0xae && bytes[513]==0xae);
}
#include "stream_period.h"
static void check_period(void)
{
    uint8_t original[512], work[512], p[512], decoded[512];
    uint32_t seed=1021;
    unsigned encoded=0, raw=0;
    for (unsigned k=1;k<=128;k++) for (unsigned noise=0;noise<=8;noise++) {
        for (unsigned i=0;i<512;i++) {
            seed=seed*1664525u+1013904223u;
            original[i]=i<k ? seed>>24 : original[i-k]+((seed>>24)&((1u<<noise)-1));
        }
        memcpy(p,original,512);
        unsigned n=str_period(p,work);
        assert(n<=512);
        if (n==512) {
            assert(!memcmp(p,original,512));
            raw++;
            continue;
        }
        encoded++;
        unsigned lag=p[0], prefix=(lag+7)&~7u;
        assert(lag>=1 && lag<=128);
        unsigned cursor=1+prefix+(512-prefix+15)/16;
        memcpy(decoded,p+1,prefix);
        for (unsigned pos=prefix;pos<512;pos+=8) {
            unsigned group=(pos-prefix)/8;
            unsigned bits=(p[1+prefix+group/2]>>((group&1)*4))&15;
            assert(bits<=8 && cursor+bits<=n);
            for (unsigned j=0;j<8;j++) {
                unsigned zig=0;
                for (unsigned t=0;t<bits;t++) {
                    unsigned b=j*bits+t;
                    zig|=((p[cursor+b/8]>>(b%8))&1u)<<t;
                }
                int delta=zig&1 ? -(int)(zig/2)-1 : (int)(zig/2);
                decoded[pos+j]=(uint8_t)(decoded[pos+j-lag]+delta);
            }
            cursor+=bits;
        }
        assert(cursor==n && !memcmp(original,decoded,512));
    }
    assert(encoded && raw);
    /* Incomplete and overlong literal streams are never decoded. */
    memset(p,0x33,128);
    memset(p+128,92,257);
    assert(str_period_steps(p,383,decoded,work)==512);
    assert(str_period_steps(p,385,decoded,work)==512);
    assert(str_period_steps(p,384,decoded,work)==41);
    p[0]=0;
    assert(str_period_steps(p,384,decoded,work)==512);
}

int main(int argc, char **argv)
{
    for (unsigned mask=0;mask<256;mask++) {
        uint32_t a=0xfefefefeu,b=0x5a5a5a5au;
        for (unsigned i=0;i<4;i++) {
            a|=((mask>>i)&1u)<<(8*i);
            b|=((mask>>(4+i))&1u)<<(8*i);
        }
        assert(str_lanes(a,b)==mask);
    }
    check_period();
    for (unsigned pred=0;pred<=6;pred++) {
        unsigned width=pred==1||pred==2 ? 128 : 64;
        unsigned blank=width==64 ? 255 : 0;
        for (unsigned count=1;count<=width;count++) {
            uint8_t test[512], original[512], scratch[512], mode=pred;
            memset(test,blank,width);
            for (unsigned i=0;i<count;i++) test[(i*73)%width]=blank^1u;
            for (unsigned i=width;i<512;i++) test[i]=(uint8_t)(i*13);
            memcpy(original,test,512);
            unsigned n=str_sparse(test,511,&mode,scratch);
            if (count+width/8>=width) {
                assert(n==511 && mode==pred && !memcmp(original,test,512));
            } else {
                assert(mode==(pred|8) && n==511-width+width/8+count);
                unsigned k=width/8;
                for (unsigned i=0;i<width;i++)
                    assert(original[i]==((test[i/8]&(1u<<(i%8))) ? test[k++] : blank));
                assert(k==width/8+count && !memcmp(original+width,test+k,511-width));
            }
        }
    }
    test_repack();
    assert(argc == 2);
    uint8_t start[] = {123, 0, 0, 0, 3, 1, 1}, caps[] = {1};
    stream_enter();
    request(STR_CAPS, caps, 1);
    assert(size == 17 && bytes[1] == STR_CAPS_R && str_get(bytes + 8) == 250000);
    /* Both legacy states and non-ADC/DC sessions leave bytes 14:15 zero. */
    uint8_t dc[] = {100, 0, 0, 0, 3, 0, 0};
    for (unsigned i = 0; i < 3; i++) {
        dc[0]++;
        dc[5] = i == 2;
        zero_q8 = i ? 0x7ff0 : 0;
        request(STR_START, dc, 7);
        assert(size == 49 && bytes[5] == STR_LIVE);
        assert(bytes[18] == (i == 1 ? 0xf0 : 0) && bytes[19] == (i == 1 ? 0x7f : 0));
        request(STR_STOP, dc, 4);
        assert(bytes[5] == STR_WAIT && !bytes[18] && !bytes[19]);
    }
    request(STR_START, start, 7);
    assert(!bytes[18] && !bytes[19]);
    assert(size == 49 && bytes[1] == STR_STATE && bytes[5] == STR_LIVE);
    sample();
    assert(size == 545);
    FILE *fixture = fopen(argv[1], "r");
    assert(fixture);
    for (unsigned i = 0; i < size; i++) {
        unsigned b;
        assert(fscanf(fixture, "%2x", &b) == 1 && bytes[i] == b);
    }
    fclose(fixture);
    request(STR_START, start, 7);
    assert(tag == 1);
    tag = 3;
    sample();
    assert(str_get(bytes + 12) == 1536 && bytes[5] == 5 && stream_view().drops == 1024);
    blocked = true;
    for (unsigned i = 0; i < STREAM_SLOTS+4; i++)
        sample();
    assert(stream_view().drops == 4096);
    blocked = false;
    pump();
    /* The published frames must survive repeated drains into the
     * unpublished slot, including the ring wrap while USB is stalled. */
    assert(size == (STREAM_SLOTS-2) * STREAM_BYTES);
    for (unsigned i = 0; i < STREAM_SLOTS-2; ++i) {
        const uint8_t *frame = bytes + i * STREAM_BYTES;
        assert(str_get(frame + 12) == (4 + i) * STREAM_N);
        for (unsigned j = 0; j < STREAM_N; ++j)
            assert(frame[28 + j] == (uint8_t)(j ^ (4 + i) ^ (j >> 8)));
    }
    sample();
    assert(bytes[5] == 6 && str_get(bytes + 12) == (STREAM_SLOTS+8) * 512);
    for (unsigned i = STREAM_SLOTS+9; i <= 65536; i++) {
        sample();
        assert(size == 545 && str_get(bytes + 12) == i * 512);
    }
    connected = false;
    stream_poll();
    assert(stream_view().mode == STR_WAIT);
    connected = true;
    start[0]++;
    request(STR_START, start, 7);
    ticks += 700;
    stream_poll();
    assert(stream_view().mode == STR_ERROR);
    start[0]++;
    request(STR_START, start, 7);
    request(STR_STOP, start, 4);
    assert(stream_view().mode == STR_WAIT);
    start[0]++;
    start[6] = 3;
    request(STR_START, start, 7);
    ticks += 2;
    size = 0;
    stream_poll();
    pump();
    assert(size == 545 && bytes[1] == STR_DATA);
    blocked = true;
    ticks += 2;
    stream_poll();
    ticks += 501;
    stream_poll();
    assert(stalled == 1 && stream_view().mode == STR_WAIT);
    blocked = false;
    uint8_t v2[]={198,0,0,0,3,1,1,25,1};
    caps[0]=2;
    request(STR_CAPS,caps,1);
    assert(size==62 && bytes[4]==2 && str_get(bytes+8)==STREAM_CLOCK && bytes[17]==39);
    assert(str_crc((const uint8_t *)"123456789",9)==0xcbf43926u);
    request(STR_START,v2,9);
    assert(size==55 && bytes[4]==2 && bytes[52]==25);
    v2[7]=13;
    request(STR_START,v2,9);
    assert(size==6 && bytes[1]==0x82 && bytes[4]==8);
    sample();
    assert(size==545 && bytes[4]==2 && str_crc(bytes+4,536)==str_get(bytes+540));
    request(STR_STATS,v2,4);
    assert(size==49 && bytes[1]==STR_STATS_R && str_get(bytes+8)==1);
    blocked=true;
    for (int j=0;j<8;j++) sample();
    blocked=false;
    pump();
    assert(size==8*545);
    for (unsigned j=0;j<8;j++) {
        uint8_t *f=bytes+j*545;
        assert(f[0]==0xaa && f[4]==2 && str_get(f+12)==512*(j+1));
        assert(str_crc(f+4,536)==str_get(f+540));
    }
    request(STR_STOP,v2,4);
    for (unsigned reason=5;reason<=7;reason++) {
        v2[0]++;
        request(STR_START,v2,9);
        assert(stream_view().mode==STR_LIVE);
        read_failure=reason==5;
        tag=reason==6 ? 65535u : 0;
        predict=reason==7;
        sample();
        assert(bytes[1]==STR_STATE && bytes[5]==STR_ERROR && bytes[6]==reason);
        assert(!str_get(bytes+20));
        read_failure=false;
        predict=false;
    }
    v2[0]++; v2[7]=11;
#ifdef STREAM_BITMAP
    v2[7]=51;
#endif
    request(STR_START,v2,9);
    assert(bytes[1]==0x82 && bytes[4]==13);
    stream_exit();
    stream_poll();
    assert(!stream_active());
#ifdef STREAM_BITMAP
    assert(entries==1 && exits==1);
    stream_enter();
    request(STR_CAPS,caps,1);
    assert(bytes[16]==255 && bytes[5]==STR_WAIT && entries==2);
    uint8_t ext[]={2,1};
    request(STR_CAPS,ext,2);
    assert(size==71 && bytes[17]==48 && bytes[65]==3 && bytes[16]==255);
    ext[1]=2;
    request(STR_CAPS,ext,2);
    assert(size==72 && bytes[17]==49 && bytes[66]==2 && bytes[16]==255);
    v2[0]++; v2[7]=2; v2[8]=3; v2[6]=4;
    request(STR_START,v2,9);
    assert(bytes[1]==0x82 && bytes[4]==13);
    v2[8]=127;
    request(STR_START,v2,9);
    assert(bytes[5]==STR_LIVE && bytes[52]==2 && bytes[53]==127);
    predict=true;
    sample();
    assert(size==31 && bytes[8]==(4|8|96|128) && bytes[16]==1 && bytes[24]==254 && bytes[25]==17);
    predict=false;
    request(STR_STOP,v2,4);
    v2[0]++; v2[8]=255;
    request(STR_START,v2,9);
    assert(bytes[5]==STR_LIVE && bytes[52]==2 && bytes[53]==255);
    request(STR_STOP,v2,4);
    ext[1]=3;
    request(STR_CAPS,ext,2);
    assert(size==73 && bytes[67]==3);
    uint8_t clustered[]={221,0,0,0,3,1,0,2,255,1};
    request(STR_START,clustered,10);
    assert(size==56 && bytes[5]==STR_LIVE && bytes[54]==1);
    predict=true;
    for (unsigned i=0;i<5;i++) { sample(); assert(!size); }
    sample();
    assert(size==417 && bytes[1]==STR_GROUP && bytes[8]==80);
    for (unsigned j=0;j<6;j++) {
        const uint8_t *p=bytes+16+j*66;
        assert(p[0]==17 && p[1]==0);
        for (int i=0;i<64;i++) assert(p[i+2]==255);
    }
    assert(str_crc(bytes+4,408)==str_get(bytes+412));
    sample();
    assert(!size);
    tag++;
    sample();
    assert(size==87 && bytes[1]==STR_GROUP && str_get(bytes+8)==6*512);
    request(STR_STATUS,clustered,4);
    assert(size==87+56 && bytes[1]==STR_GROUP && str_get(bytes+8)==8*512+1);
    assert(bytes[88]==STR_STATE);
    sample();
    predict=false;
    sample();
    assert(size==87+5+((unsigned)bytes[89]<<8)+bytes[90] && bytes[1]==STR_GROUP &&
           bytes[88]==STR_COMPACT && size>87+30);
    assert(str_get(bytes+8)==9*512 && (str_get(bytes+95)&~511u)==10*512);
    predict=true;
    sample();
    request(STR_STOP,clustered,4);
    assert(size==87+56 && bytes[1]==STR_GROUP && bytes[88]==STR_STATE);
    clustered[0]++;
    clustered[9]=3;
    request(STR_START,clustered,10);
    assert(size==56 && bytes[54]==3);
    sample();
    request(STR_STOP,clustered,4);
    assert(size==31+56 && bytes[1]==STR_GROUP && bytes[16]==17 && bytes[17]==128);
    predict=false;
    ext[1]=7;
    request(STR_CAPS,ext,2);
    assert(size==73 && bytes[67]==59);
    clustered[0]++;
    clustered[9]=59;
    request(STR_START,clustered,10);
    assert(size==56 && bytes[54]==59);
    request(STR_STOP,clustered,4);
    ext[1]=6;
    request(STR_CAPS,ext,2);
    assert(size==73 && bytes[67]==27);
    clustered[0]++;
    clustered[9]=27;
    request(STR_START,clustered,10);
    assert(size==56 && bytes[54]==27);
    /* Queue an A6, an A5 and a second A6 while USB is busy. Check
     * that both mixed boundaries share a packet. Stop stays separate. */
    blocked=true;
    predict=true;
    for (unsigned i=0;i<6;i++) sample();
    predict=false;
    sample();
    predict=true;
    for (unsigned i=0;i<6;i++) sample();
    predict=false;
    request(STR_STOP,clustered,4);
    assert(!size);
    blocked=false;
    packets=short_packets=0;
    pump();
    unsigned off=0;
    const unsigned types[]={STR_GROUP,STR_COMPACT,STR_GROUP,STR_STATE};
    for (unsigned i=0;i<4;i++) {
        const uint8_t *f=bytes+off;
        assert(f[0]==0xaa && f[1]==types[i]);
        unsigned length=5u+(f[2]<<8)+f[3];
        assert(off+length<=size);
        if (i<3) assert(str_get(f+length-5)==str_crc(f+4,length-9));
        off+=length;
    }
    assert(off==size && short_packets==2 && packets==(size-56+63)/64+1);
    ext[1]=5;
    request(STR_CAPS,ext,2);
    assert(size==73 && bytes[67]==11);
    clustered[0]++;
    clustered[9]=11;
    request(STR_START,clustered,10);
    assert(size==56 && bytes[54]==11);
    request(STR_STOP,clustered,4);
    ext[1]=4;
    request(STR_CAPS,ext,2);
    assert(size==73 && bytes[67]==4);
    clustered[0]++;
    clustered[9]=4;
    request(STR_START,clustered,10);
    assert(size==6 && bytes[1]==0x82);
    clustered[7]=5;
    request(STR_START,clustered,10);
    assert(size==56 && bytes[54]==4);
    predict=noisy=true;
    sample(); assert(!size);
    sample();
    assert(bytes[1]==STR_GROUP && bytes[8]==16 && bytes[16]==80);
    unsigned count=bytes[17];
    assert(count>=130 && count<=252 && size==21+count*2);
    assert(!memcmp(bytes+16,bytes+16+count,count));
    sample(); assert(!size);
    predict=noisy=false;
    sample();
    assert(bytes[1]==STR_GROUP && bytes[8]==0 && bytes[22+count]==STR_COMPACT);
    request(STR_STOP,clustered,4);
    /* A pending group followed by a periodic step bank must publish
     * the two frames in order, even when the candidate slot wraps. */
    clustered[0]++;
    clustered[7]=8;
    request(STR_START,clustered,10);
    assert(size==56 && bytes[54]==4);
    predict=noisy=true;
    sample(); assert(!size);
    noisy=false;
    periodic=true;
    sample();
    assert(bytes[1]==STR_GROUP && bytes[22+count]==STR_COMPACT);
    assert(bytes[29+count]==0x78 && bytes[37+count]==8);
    blocked=true;
    for (unsigned i=0;i<STREAM_SLOTS-2;i++) sample();
    blocked=false;
    pump();
    assert(size==62*(STREAM_SLOTS-2));
    for (unsigned i=0;i<STREAM_SLOTS-2;i++) {
        const uint8_t *f=bytes+62*i;
        assert(f[1]==STR_COMPACT && f[16]==8 && str_get(f+8)==(i+2)*512+0x78);
        assert(str_get(f+57)==str_crc(f+4,53));
    }
    predict=periodic=false;
    request(STR_STOP,clustered,4);
    v2[0]++; v2[7]=3; v2[8]=3;
    request(STR_START,v2,9);
    assert(bytes[5]==STR_LIVE && bytes[53]==3);
    request(STR_STOP,v2,4);
    v2[0]++; v2[8]=7; v2[6]=1;
    request(STR_START,v2,9);
    assert(bytes[5]==STR_LIVE && bytes[53]==7);
    sample();
    assert(size==533 && bytes[1]==STR_COMPACT && str_get(bytes+4)==str_get(v2));
    assert(str_get(bytes+8)==4 && str_crc(bytes+4,524)==str_get(bytes+528));
    sample();
    assert(str_get(bytes+8)==516);
    request(STR_STOP,v2,4);
    v2[0]++; v2[8]=15; v2[6]=5;
    request(STR_START,v2,9);
    assert(bytes[5]==STR_LIVE && bytes[53]==15);
    predict=true;
    sample();
    assert(size==150 && bytes[8]==(4|8|16));
    request(STR_STOP,v2,4);
    v2[0]++; v2[8]=31;
    request(STR_START,v2,9);
    assert(bytes[5]==STR_LIVE && bytes[53]==31);
    sample();
    assert(size==86 && bytes[8]==(4|8|96) && bytes[80]==17);
    predict=false;
    request(STR_STOP,v2,4);
    v2[0]++; v2[6]=6;
    request(STR_START,v2,9);
    assert(bytes[1]==0x82 && bytes[4]==13);
    v2[8]=63;
    request(STR_START,v2,9);
    assert(bytes[5]==STR_LIVE && bytes[53]==63);
    sample();
    assert(size<533 && bytes[8]==(4|8|112) && bytes[16]==1);
    request(STR_STOP,v2,4);
    v2[0]++; v2[6]=1;
    request(STR_START,v2,9);
    sample();
    assert(size==533 && bytes[8]==4);
    for (unsigned n=65;n<=512;n++) {
        unsigned total=str_compact(bytes,7,1ull<<44,3,n);
        assert(total==21+n && bytes[8]==(n<512 ? 11 : 3) && bytes[13]==16);
        uint8_t x=0;
        for (unsigned k=1;k<total;k++) x^=bytes[k];
        assert(!x && str_get(bytes+16+n)==str_crc(bytes+4,12+n));
    }
    stream_exit(); stream_poll();
    assert(exits==2 && !stream_active());
    image_fault=true;
    stream_enter();
    request(STR_START,v2,9);
    assert(bytes[1]==0x82 && bytes[4]==15 && stream_view().mode==STR_IMAGE_ERROR);
    connected=false;
    stream_poll();
    connected=true;
    request(STR_CAPS,caps,1);
    assert(bytes[5]==STR_IMAGE_ERROR && bytes[16]==1);
    stream_exit(); stream_poll();
    assert(stream_active() && stream_view().mode==STR_IMAGE_ERROR);
    image_fault=false;
    stream_exit(); stream_poll();
    assert(!stream_active() && exits==4);
#endif
    puts("PASS framing, retry, overflow, wrap, timeout, disconnect, stop");
}
