#include "als162.h"
#include <stdio.h>
#include <assert.h>
#include <math.h>
/* Five weak off-air frames. Leave-one-out alone gave 02:40 on row
 * four at 02:06 CET. All four minute codewords differed by >=2 bits.
 * No host timestamp is available to the decoder. */
static void weak_rows(void) {
    static const float rows[][15]={
        {2.4814887f, 0.1481127f, 0.4689702f, -1.5358906f, -0.8953370f, 1.5896442f, -0.4854393f, -0.7853278f, -1.8745557f, -0.2960915f, 1.1927681f, -0.8206309f, -0.1855305f, 0.7907763f, 1.4110578f},
        {-1.8523296f, -2.1695561f, -0.3332549f, -0.5398551f, 0.9874412f, -0.4217546f, 0.0608984f, 1.0558629f, -0.1810076f, 0.1783475f, -1.2583866f, -0.3203992f, -0.4600292f, 0.0833288f, 0.2657779f},
        {1.6336410f, 0.1230165f, -0.6499895f, -0.0183244f, 3.0000000f, 0.8927565f, -0.5534342f, -0.8438586f, -1.4992150f, 2.1789572f, -1.5859010f, -0.1015231f, -1.0564162f, 0.3845726f, 1.4119596f},
        {-0.7725472f, 0.3860028f, 0.2647107f, -1.0056634f, -0.4984066f, -1.3525653f, 1.0546823f, 0.0728139f, -1.0903692f, 2.9340413f, -0.7087377f, -1.3214140f, -1.9536812f, -0.6863626f, 1.3985573f},
        {0.3115040f, 0.2537051f, -0.3052726f, -0.5199441f, -0.4000016f, 1.3628442f, -0.8924434f, 0.5509813f, -1.7850960f, 2.2345240f, -0.3668109f, -0.1460543f, -0.5645430f, -0.4454364f, 0.7365876f}
    };
    als_clock a;
    als_init(&a);
    for(unsigned i=0;i<5;i++) {
        for(int j=0;j<15;j++) a.soft[a.frame%ALS_WINDOW][21+j]=rows[i][j];
        als_finish(&a,60000*(i+1));
        assert(!a.out.verified && !a.out.confidence[0]);
        if(i<4) assert(!a.out.confidence[1]);
        else assert(a.out.confidence[1]==1 && a.out.date.hour==2);
    }
}
/* At 02:17 CET the live receiver reported 07. The last row was
 * 0x43 (bad parity). Construct the earlier rows to exercise the false
 * consensus, including one complete 07 and one erased negative bit. */
static void false_hour(void) {
    als_clock a;
    als_init(&a);
    const unsigned words[]={0x47,0x46,0x45,0x47,0x43};
    const float live[]={2.71f,1.39f,-1.34f,-1.53f,-.76f,-1.75f,3.f};
    for(unsigned f=0;f<5;f++){
        float *h=a.soft[a.frame%ALS_WINDOW]+29;
        for(int j=0;j<7;j++) h[j]=(words[f]>>j)&1 ? 2.f:-2.f;
        if(f==3) h[4]=0;
        if(f==4) for(int j=0;j<7;j++) h[j]=live[j];
        als_finish(&a,60000*(f+1));
        assert(!a.out.confidence[1] && !a.out.estimated);
    }
    assert(a.out.margin[1]>1 && (a.out.unstable&2));
}
/* Time-only input across midnight, then wrap the entire soft-symbol ring.
 * Deliberately omit the date so the full-frame verifier cannot help. */
static void time_only(void) {
    als_clock a;
    als_init(&a);
    for(unsigned i=0;i<ALS_WINDOW+8;i++) {
        unsigned min=(23*60+54+i)%1440;
        float *b=a.soft[a.frame%ALS_WINDOW];
        for(unsigned j=0;j<2;j++) {
            unsigned v=j?min/60:min%60;
            unsigned u=(v/10)*16+v%10, n=j?6:7;
            u|=(unsigned)__builtin_parity(u)<<n;
            for(unsigned k=0;k<=n;k++) b[(j?29:21)+k]=(u>>k)&1 ? 1.f:-1.f;
        }
        als_finish(&a,60000*(i+1));
        assert(!a.out.verified && !a.out.confidence[2]);
        if(i>=2) {
            assert(a.out.estimated && a.out.date.minute==(int)(min%60));
            assert(a.out.confidence[1] && a.out.date.hour==(int)(min/60));
        }
    }
}
static void retained(void) {
    als_clock a;
    als_init(&a);
    for(unsigned n=1;n<=21;n++) {
        a.soft[a.frame%ALS_WINDOW][0]=(float)n;
        a.marker_gap=true;
        als_finish(&a,n*60000);
        if(n==11 || n==16) {
            a.soft[a.frame%ALS_WINDOW][0]=42;
            als_reacquire(&a);
            assert(!a.out.window && !a.out.aligned && !a.out.carrier);
            assert(!a.soft[a.frame%ALS_WINDOW][0]);
        }
    }
    assert(a.out.frames==21 && a.out.window==5 && als_stored(&a)==15);
    for(unsigned n=7;n<=21;n++) {
        unsigned i=(n-1)%ALS_WINDOW;
        assert(a.soft[i][0]==(float)n && a.boundary[i]==60000*n);
        assert(a.segment[i]==(unsigned)(n>11)+(n>16));
    }
    assert(als_profile(&a) && !als_profile(&a));
    for(unsigned i=0;i<ALS_SEARCH_STEPS;i++) als_feed(&a,0,0,false,i*5/2);
    assert(a.profiles==1 && !a.ranked && !a.out.estimated && !a.out.verified);
    assert(a.frame==21 && a.out.window==5 && als_stored(&a)==15);
}
int main(int argc,char **argv) {
    retained();
    time_only();
    false_hour();
    weak_rows();
    als_clock a;
    als_init(&a);
    if(argc==2 && argv[1][0]=='s') {
        unsigned n=0;
        while(fread(a.soft[a.frame%ALS_WINDOW],sizeof(float),60,stdin)==60) {
            /* The snapshot contains soft data only, no marker continuity.
             * Never promote a replay to a verified clock. */
            a.marker_gap=true;
            als_finish(&a,60000*(++n));
            printf("row=%u hour=%d minute=%d margins=%.2f/%.2f unstable=%u\n",
                   n,a.out.confidence[1]?a.out.date.hour:-1,
                   a.out.confidence[0]?a.out.date.minute:-1,
                   a.out.margin[1],a.out.margin[0],a.out.unstable);
        }
        return 0;
    }
    float v[3];
    unsigned n=0,frames=0;
    while(fread(v,sizeof(v),1,stdin)) {
        als_feed(&a,v[0],v[1],v[2],n*5/2);
        n++;
        if(a.out.frames!=frames || n%24000==0) {
            frames=a.out.frames;
            printf("t=%u hz=%.2f offset=%.4f quality=%.2f carrier=%d sync=%d frames=%u est=%u verified=%u time=%02d:%02d valid(M/H/D)=%u/%u/%u\n",
                n/400,a.out.offset,a.offset/80.,a.out.quality,a.out.carrier,a.out.aligned,frames,
                a.out.estimated,a.out.verified,a.out.date.hour,a.out.date.minute,a.out.confidence[0],a.out.confidence[1],a.out.confidence[2]);
        }
    }
    assert(argc==2);
    switch(argv[1][0]) {
        case 'w': assert(a.out.aligned && !a.out.good && fabs(a.offset/80.-4.79)<.05);
            /* The six-minute recording starts just before the inferred
             * 23:26 announcement. 23:31 is the last complete boundary. */
            assert(a.ranked && !a.profiles);
            assert(a.out.estimated && !a.out.verified &&
                   a.out.confidence[0] && a.out.confidence[1] && a.out.confidence[2]);
            assert(a.out.date.hour==23 && a.out.date.minute==31 &&
                   a.out.date.year==2026 && a.out.date.month==12 && a.out.date.day==25);
            puts("PASS radio-only estimate 2026-12-25 23:31");
            break;
        case 'c': assert(a.out.verified && a.out.date.hour==12 && a.out.date.minute==38);break;
        case 'p': assert(a.out.estimated && a.out.date.minute==38 &&
            a.out.confidence[0]==1 && !a.out.confidence[1] && !a.out.confidence[2]);break;
        case 'f': assert(!a.out.aligned && !a.out.window && a.out.good);break;
        case 'n': assert(!a.out.good);break;
    }
}
