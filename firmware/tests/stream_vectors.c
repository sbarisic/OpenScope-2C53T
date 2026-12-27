/* Emit deterministic compact frames for the Windows decoder. The shared
 * fixture locks down the on-wire bytes including CRC, length and XOR. */
#include <assert.h>
#include <stdio.h>
#include "stream_wire.h"
#include "stream_pack.h"
#include "stream_period.h"
#include "stream_binary.h"
#include "stream_predict.h"

/* One sparse ternary and one dense binary bank with outliers. */
static void grouped_vector(void)
{
    uint8_t f[STREAM_BYTES]={0}, work[512];
    str_put(f+4,123,4);
    str_put(f+8,6*512+16,8);
    unsigned offset=16;
    for (unsigned bank=0;bank<2;bank++) {
        uint8_t p[512]={0};
        unsigned n=128, prev=0;
        for (unsigned i=0;i<512;i++) {
            unsigned sample=bank ? (i==15 || i==511 ? 218 : 117+(i&1)) :
                (i%17==0 ? 120+2*((i/17)&1) : 121);
            unsigned delta=(sample-prev)&255;
            unsigned code=(!i || (delta>1 && delta!=255)) ? 3 : delta==255 ? 2 : delta;
            p[i/4]|=code<<(2*(i&3));
            if (code==3) p[n++]=(uint8_t)sample;
            prev=sample;
        }
        unsigned bytes=str_binary(p,n,work,f+offset,3);
        assert(bytes && f[offset+1]==(bank ? 2 : 128));
        offset+=bytes;
    }
    str_put(f+offset,str_crc(f+4,offset-4),4);
    unsigned total=str_wrap(f,STR_GROUP,offset);
    for (unsigned i=0;i<total;i++) printf("%02x",f[i]);
    puts("");
}

/* Moving pairs with a nearby excursion, a long hop and both rails. */
static void moving_vector(void)
{
    uint8_t f[STREAM_BYTES]={0}, p[512]={0}, work[512];
    str_put(f+4,123,4);
    str_put(f+8,10*512,8);
    unsigned n=128, prev=0;
    for (unsigned i=0;i<512;i++) {
        unsigned sample=i==47 ? 127 : i==511 ? 255 :
            (i<256 ? 128 : i<384 ? 135 : 0)+(i&1);
        unsigned delta=(sample-prev)&255;
        unsigned code=(!i || (delta>1 && delta!=255)) ? 3 : delta==255 ? 2 : delta;
        p[i/4]|=code<<(2*(i&3));
        if (code==3) p[n++]=(uint8_t)sample;
        prev=sample;
    }
    unsigned bytes=str_binary(p,n,work,f+16,11);
    assert(bytes && f[17]>=0x21 && f[17]<=0x32);
    str_put(f+16+bytes,str_crc(f+4,12+bytes),4);
    unsigned total=str_wrap(f,STR_GROUP,16+bytes);
    for (unsigned i=0;i<total;i++) printf("%02x",f[i]);
    puts("");
}

static void hop_vector(void)
{
    uint8_t f[STREAM_BYTES]={0}, p[512]={0}, work[512];
    str_put(f+4,123,4);
    str_put(f+8,11*512,8);
    unsigned n=128, prev=0;
    for (unsigned i=0;i<512;i++) {
        unsigned sample=i==69 ? 128 : i==70 ? 127 : i==344 ? 60 :
            (i<256 ? 129 : 133)+(i&1);
        unsigned delta=(sample-prev)&255;
        unsigned code=(!i || (delta>1 && delta!=255)) ? 3 : delta==255 ? 2 : delta;
        p[i/4]|=code<<(2*(i&3));
        if (code==3) p[n++]=(uint8_t)sample;
        prev=sample;
    }
    unsigned bytes=str_binary(p,n,work,f+16,27);
    assert(bytes && f[17]>=0x51 && f[17]<=0x74);
    str_put(f+16+bytes,str_crc(f+4,12+bytes),4);
    unsigned total=str_wrap(f,STR_GROUP,16+bytes);
    for (unsigned i=0;i<total;i++) printf("%02x",f[i]);
    puts("");
}

static void sparse_plane_vector(void)
{
    uint8_t f[STREAM_BYTES]={0}, work[512];
    str_put(f+4,123,4);
    str_put(f+8,12*512+16,8);
    unsigned offset=16;
    for (unsigned bank=0;bank<2;bank++) {
        uint8_t p[145]={0};
        for (unsigned j=0;j<=16;j++) {
            p[j*6]=3;
            p[128+j]=100+bank+2*(j&1);
        }
        /* Toggle samples in both the first and last bitmap positions. */
        p[0]|=(1u<<2)|(2u<<4);
        p[127]|=1u<<6;
        unsigned n=str_binary(p,sizeof p,work,f+offset,59);
        assert(n==37 && f[offset+1]==0x81);
        offset+=n;
    }
    str_put(f+offset,str_crc(f+4,offset-4),4);
    unsigned total=str_wrap(f,STR_GROUP,offset);
    for (unsigned i=0;i<total;i++) printf("%02x",f[i]);
    puts("");
}

static void predictor_vector(void)
{
    uint8_t f[STREAM_BYTES]={0}, p[256];
    str_put(f+4,123,4);
    str_put(f+8,8*512+16,8);
    unsigned offset=16;
    memset(p,3,128);
    for (unsigned bank=0;bank<2;bank++) {
        for (unsigned i=0;i<128;i++)
            p[i+128]=(uint8_t)((i%23==0) ? i*43 : (bank ? 251 : 2)+(i&1)*2);
        unsigned n=str_predict(p,sizeof p,f+offset);
        assert(n>=130 && n<=STR_PREDICT_MAX);
        offset+=n;
    }
    str_put(f+offset,str_crc(f+4,offset-4),4);
    unsigned total=str_wrap(f,STR_GROUP,offset);
    for (unsigned i=0;i<total;i++) printf("%02x",f[i]);
    puts("");
}

int main(void)
{
    for (unsigned block=0;block<6;block++) {
        uint8_t f[STREAM_BYTES]={0}, work[512], *p=f+16;
        uint8_t mode=0;
        unsigned n=0;
        switch (block) {
        case 0:
        case 1:
            memset(p,255,64);
            n=64;
            for (unsigned i=0;i<512;i+=49) {
                p[i/8]&=~(1u<<(i%8));
                p[n++]=90+((i/49)&3)*(block ? 5 : 1);
            }
            break;
        case 2:
            mode=1;
            p[0]=3;
            p[128]=0;
            n=129;
            for (unsigned i=33;i<512;i+=33)
                p[i/4]|=((i/33)&1 ? 2 : 1)<<(2*(i%4));
            break;
        case 3:
            mode=2;
            p[0]=3|(3<<2);
            p[128]=15;
            p[129]=20;
            n=130;
            break;
        case 5:
            mode=1;
            p[0]=3;
            p[128]=255;
            n=129;
            for (unsigned i=1;i<512;i++) {
                unsigned step=i%10;
                unsigned symbol=step>=3 && step<=6 ? 3 : step==1 ? 1 : step==2 ? 2 : 0;
                p[i/4]|=symbol<<(2*(i%4));
                if (symbol==3) {
                    const int deltas[]={2,-2,3,-3,4,-4,45,-45};
                    p[n]=(uint8_t)(p[n-1]+deltas[(n-129)%8]);
                    n++;
                }
            }
            break;
        default:
            for (unsigned i=0;i<512;i++)
                p[i]=(uint8_t)(i%17*53+(i%61==0));
            n=str_period(p,work);
            assert(n<512);
            mode=7;
            break;
        }
        n=str_repack(p,n,&mode);
        n=str_delta(p,n,&mode,work);
        n=str_sparse(p,n,&mode,work);
        const uint8_t modes[]={12,13,14,10,7,15};
        assert(mode==modes[block]);
        unsigned total=str_compact(f,123,block*512,mode<<4,n);
        for (unsigned i=0;i<total;i++) printf("%02x",f[i]);
        puts("");
    }
    grouped_vector();
    predictor_vector();
    moving_vector();
    hop_vector();
    sparse_plane_vector();
}
