// Phase decoder for the Allouis 162 kHz signal. The position code after
// the two data windows describes the following second. Time is announced
// for the next minute. No wall clock, NTP or PC timestamp enters this module.
#include "als162.h"
#include "hot.h"
#include "als_codes.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

static int days(int y,int m) {
    static const char n[]={0,31,28,31,30,31,30,31,31,30,31,30,31};
    return n[m]+(m==2 && y%4==0 && (y%100!=0 || y%400==0));
}
bool clock_calendar(int y,int mo,int d,int w) {
    if(y<0 || y>99 || mo<1 || mo>12 || d<1 || d>days(y+2000,mo)) return false;
    int dow=5+y*365+(y+3)/4+d-1;
    for(int j=1;j<mo;j++) dow+=days(y+2000,j);
    return w==1+dow%7;
}
void als_advance(als_date *d,unsigned seconds) {
    unsigned t=d->second+60*(d->minute+60*d->hour)+seconds;
    d->hour=t/3600%24; d->minute=t/60%60; d->second=t%60;
    if(!d->year) return;
    for(unsigned i=t/86400;i;i--) if(++d->day>days(d->year,d->month)) {
        d->day=1;
        if(++d->month>12){ d->year++; d->month=1; }
    }
}
static unsigned bits(const float *b,int n) {
    unsigned v=0;
    for(int i=0;i<n;i++) v|=(unsigned)(b[i]>0)<<i;
    return v;
}
static int decimal(unsigned b) {return (b&15)>9 ? -1 : (int)(b>>4)*10+(int)(b&15);}
bool als_frame(const float *b,als_date *out) {
    for(int i=17;i<=58;i++) if(!isfinite(b[i]) || fabsf(b[i])<0.08f) return false;
    if((b[17]>0)==(b[18]>0) || b[20]<=0 || b[19]>0) return false;
    if(__builtin_parity(bits(b+21,8)) || __builtin_parity(bits(b+29,7)) ||
       __builtin_parity(bits(b+36,23))) return false;
    int m=decimal(bits(b+21,7)),h=decimal(bits(b+29,6)),d=decimal(bits(b+36,6));
    int w=bits(b+42,3),mo=decimal(bits(b+45,5)),y=decimal(bits(b+50,8));
    if(!clock_calendar(y,mo,d,w) || h<0 || h>23 || m<0 || m>59) return false;
    unsigned count=__builtin_popcount(bits(b+21,15))+__builtin_popcount(bits(b+36,23));
    for(unsigned j=3;j<=6;j++)
        if(!isfinite(b[j]) || fabsf(b[j])<.08f || (b[j]>0)!=((count>>(j-2))&1u)) return false;
    *out=(als_date){2000+y,mo,d,h,m,0,b[17]>0};
    return true;
}

static unsigned code(unsigned v,int n) {
    unsigned x=v%10+16*(v/10);
    return x|((unsigned)__builtin_parity(x)<<n);
}
/* Every hypothesis is the value at THIS boundary. Use parity as a
 * soft bit, never as proof. Omit an entire minute at a time. */
static unsigned projected(unsigned t,unsigned f,unsigned field,int minute)
{
    /* Without a minute estimate, never assume an hour carry. */
    unsigned k=field ? (t+24-(minute>=0 && (int)f>minute))%24 : (t+60-f)%60;
    return code(k,field?6:7);
}

static SDR_HOT int estimate(als_clock *a,int field,int minute)
{
    als_status *s=&a->out;
    unsigned width=field?7:8, count=s->window;
    float high[ALS_WINDOW+1], runner[ALS_WINDOW+1], score[ALS_WINDOW];
    int winner[ALS_WINDOW+1];
    /* Score each candidate once, subtracting each row for leave-one-out.
     * The last slot includes all minutes. Work is linear in window size. */
    for(unsigned j=0;j<=count;j++) {high[j]=runner[j]=-1e9f;winner[j]=-1;}
    for(int t=0;t<(field?24:60);t++) {
        float total=0;
        for(unsigned f=0;f<count;f++) {
            const float *b=a->soft[(a->frame-f)%ALS_WINDOW]+(field?29:21);
            unsigned u=projected(t,f,field,minute);
            float part=0;
            for(unsigned j=0;j<width;j++) part+=(u>>j)&1 ? b[j] : -b[j];
            score[f]=part;
            total+=part;
        }
        for(unsigned j=0;j<=count;j++) {
            float v=total-(j<count?score[j]:0);
            if(v>high[j]) {runner[j]=high[j];high[j]=v;winner[j]=t;}
            else if(v>runner[j]) runner[j]=v;
        }
    }
    int best=winner[count];
    s->margin[field]=high[count]-runner[count];
    if(count<3) return -1;
    if(s->margin[field]<1.0f) {s->unstable|=1u<<field; return -1;}
    unsigned support=0,near=0,exact=0;
    for(unsigned f=0;f<count;f++) {
        const float *b=a->soft[(a->frame-f)%ALS_WINDOW]+(field?29:21);
        unsigned present=0;
        for(unsigned i=0;i<width;i++) present+=fabsf(b[i])>=.08f;
        support+=present>=5;
        /* Stable sums alone can select a code that no individual minute
         * supports. Require a whole codeword, or two within one bit. */
        unsigned errors=__builtin_popcount(bits(b,width)^projected(best,f,field,minute));
        exact+=!errors && present==width;
        near+=errors<=1 && present>=width-1;
        if(winner[f]!=best || high[f]-runner[f]<=.1f) {
            s->unstable|=1u<<field; return -1;
        }
    }
    /* A repeated hour can get a huge margin from the same bit error.
     * Without sequence support insist on two complete parity matches. */
    if(support<3 || (field ? exact<2 : (!exact && near<2))) {
        s->unstable|=1u<<field;return -1;
    }
    return best;
}
/* Compact version of the recording decoder. Each legal calendar word
 * contributes its soft score plus a bit-count term shared by every other
 * date of that weight. A second-best date matters even within one group.
 * No RTC, PC clock, or assumed year. */
typedef als_rank ranking;
static inline void offer(ranking *r,float score,int value)
{
    if(score>r->best) {
        r->second=r->best; r->best=score; r->value=value;
    } else if(score>r->second) r->second=score;
}
static float dot(const float *b,unsigned word,unsigned n)
{
    float s=0;
    for(unsigned i=0;i<n;i++) s+=(word>>i)&1 ? b[i] : -b[i];
    return s;
}
typedef struct {float score; unsigned ones;} part;
static part piece(const float *b,unsigned v,unsigned n)
{
    unsigned x=v%10+16*(v/10);
    return (part){dot(b,x,n),__builtin_popcount(x)};
}
static SDR_HOT void rank_dates(const float *b,ranking *group,unsigned first)
{
    part day[32],week[8],month[13];
    for(unsigned j=1;j<=31;j++) day[j]=piece(b,j,6);
    for(unsigned j=1;j<=7;j++) week[j]=piece(b+6,j,3);
    for(unsigned j=1;j<=12;j++) month[j]=piece(b+9,j,5);
    unsigned w=1+(5+365*first+(first+3)/4)%7; /* Saturday, 2000-01-01. */
    for(unsigned y=first;y<first+5;y++) {
        part year=piece(b+14,y,8);
        for(unsigned m=1;m<=12;m++) {
            unsigned n=days(2000+y,m),ones=year.ones+month[m].ones;
            float base=year.score+month[m].score;
            for(unsigned j=1;j<=n;j++) {
                unsigned k=ones+day[j].ones+week[w].ones;
                float s=base+day[j].score+week[w].score+((k&1)?b[22]:-b[22]);
                offer(&group[(k+1)/2],s,(y<<9)|(m<<5)|j);
                if(++w>7) w=1;
            }
        }
    }
}
/* Rank all 1440 sequences. Split the hour sums before/after a carry.
 * For each minute the four bit-count symbols depend only on the combined
 * weights, so cache them by half-weight instead of rescoring every date.
 * A midnight crossing keeps the simpler rollover-aware time path. */
enum { DATE_STEPS=20, SEARCH_STEPS=ALS_SEARCH_STEPS };
_Static_assert(SEARCH_STEPS==DATE_STEPS+60,"one step per minute hypothesis");
static const ranking blank={-1e9f,-1e9f,-1};

/* By the end of second 58 all payload bits are available. Spread the
 * calendar and sequence search over 80 input samples (200 ms) during
 * second 59. The capture queue only covers 39 ms. Publish at the actual
 * minute boundary, or omit the refinement if synchronization changed. */
static void prepare(als_clock *a)
{
    als_search *work=&a->search;
    *work=(als_search){0};
    unsigned count=a->out.window;
    if(count<ALS_WINDOW) ++count;
    if(count<5 || a->out.verified) return;
    float *sum=work->sum;
    unsigned seen=0,marks=0;
    for(unsigned f=0;f<count;f++) {
        const float *b=a->soft[(a->frame-f)%ALS_WINDOW];
        for(unsigned j=0;j<23;j++){
            sum[j]+=b[36+j]; seen+=fabsf(b[36+j])>=.08f;
        }
        for(unsigned j=3;j<=6;j++) marks+=fabsf(b[j])>=.08f;
    }
    if(seen<4*18 || marks<12) return;
    work->count=count;
    work->times=work->plain=work->date=blank;
    for(int k=0;k<12;k++) work->group[k]=blank;
}
static SDR_HOT void search_step(als_clock *a)
{
    als_search *work=&a->search;
    unsigned count=work->count,step=work->step++;
    ranking *group=work->group;
    if(step<DATE_STEPS) {
        rank_dates(work->sum,group,step*5);
    } else {
        unsigned minute=step-DATE_STEPS;
        float hour[2][7]={{0}}, extra[2][15]={{0}}, ms=0;
        for(unsigned f=0;f<count;f++) {
            const float *b=a->soft[(a->frame-f)%ALS_WINDOW];
            unsigned carry=f>minute,word=projected(minute,f,0,minute);
            ms+=dot(b+21,word,8);
            for(unsigned j=0;j<7;j++) hour[carry][j]+=b[29+j];
            unsigned w=__builtin_popcount(word)/2;
            for(unsigned k=0;k<15;k++) extra[carry][k]+=dot(b+3,w+k,4);
        }
        for(unsigned t=0;t<24;t++) {
            unsigned now=code(t,6),prev=code((t+23)%24,6);
            unsigned wn=__builtin_popcount(now)/2,wp=__builtin_popcount(prev)/2;
            float s=ms+dot(hour[0],now,7)+dot(hour[1],prev,7);
            int id=60*t+minute;
            offer(&work->plain,s,id);
            ranking r=blank;
            for(unsigned k=0;k<12;k++) {
                if(group[k].value<0) continue;
                float bonus=extra[0][k+wn]+extra[1][k+wp];
                offer(&r,group[k].best+bonus,group[k].value);
                offer(&r,group[k].second+bonus,-1);
            }
            if(s+r.best>work->times.best) work->date=r;
            offer(&work->times,s+r.best,id);
        }
    }
    if(work->step==SEARCH_STEPS) {
        if(work->profile) {
            /* The USB timing probe must never publish an estimate. */
            work->count=0;
            ++a->profiles;
        } else ++a->ranked;
    }
}
/* Time one full-window pass on the receiver, even before 16 minutes
 * have elapsed. Empty slots are zero. No results enter the live clock.
 * The real search always preempts this optional diagnostic. */
bool als_profile(als_clock *a)
{
    if(a->search.count) return false;
    a->search=(als_search){.count=ALS_WINDOW,.profile=true,.times=blank,.plain=blank,.date=blank};
    for(unsigned k=0;k<12;k++) a->search.group[k]=blank;
    for(unsigned f=0;f<ALS_WINDOW;f++)
        for(unsigned j=0;j<23;j++) a->search.sum[j]+=a->soft[f][36+j];
    return true;
}
static bool refine(als_clock *a,int *m,int *h,als_date *d)
{
    als_search *work=&a->search;
    unsigned count=work->count;
    if(work->profile || !count || work->step!=SEARCH_STEPS || count!=a->out.window) return false;
    ranking plain=work->plain,times=work->times,date=work->date;
    /* Time alone must support the same winner. Unstable minute estimates
     * need an extra observation and wider separation from alternatives. */
    float required=*m<0 ? 5.f : 3.f;
    if((*m<0 && count<6) || plain.value!=times.value ||
       plain.best-plain.second<required || times.best-times.second<required ||
       (unsigned)times.value+1<count) return false;
    if((*m>=0 && *m!=times.value%60) || (*h>=0 && *h!=times.value/60)) return false;
    *m=times.value%60;
    *h=times.value/60;
    a->out.unstable&=~3u;
    if(date.best-date.second<3.f) return false;
    d->year=2000+(date.value>>9); d->month=(date.value>>5)&15; d->day=date.value&31;
    return true;
}
static bool calendar(const float *b,als_date *d)
{
    for(int i=36;i<=58;i++) if(!isfinite(b[i]) || fabsf(b[i])<.08f) return false;
    if(__builtin_parity(bits(b+36,23))) return false;
    int day=decimal(bits(b+36,6)),mo=decimal(bits(b+45,5)),y=decimal(bits(b+50,8));
    if(y<0 || mo<1 || mo>12 || day<1 || day>days(y+2000,mo)) return false;
    int dow=5+y*365+(y+3)/4+day-1;
    for(int j=1;j<mo;j++) dow+=days(y+2000,j);
    if((int)bits(b+42,3)!=1+dow%7) return false;
    d->year=2000+y; d->month=mo; d->day=day;
    return true;
}
static void commit_frame(als_clock *a,uint32_t ms)
{
    /* A lost boundary must never make two distant rows look consecutive.
     * Timestamp subtraction is modulo 2^32, including across tick wrap. */
    if(a->out.window) {
        uint32_t elapsed=ms-a->boundary[(a->frame-1)%ALS_WINDOW];
        if(elapsed<58000u || elapsed>62000u) {
            ++a->run;
            a->valid=a->out.window=a->search.count=0;
            a->marker_gap=true;
        }
    }
    a->boundary[a->frame%ALS_WINDOW]=ms;
    a->segment[a->frame%ALS_WINDOW]=a->run;
    als_date d={0};
    als_status *s=&a->out;
    float *b=a->soft[a->frame%ALS_WINDOW];
    bool good=!a->marker_gap && als_frame(b,&d);
    s->frames++;
    s->rejected+=!good;
    s->parity_errors+=(__builtin_parity(bits(b+21,8)) || __builtin_parity(bits(b+29,7)) ||
                       __builtin_parity(bits(b+36,23)));
    s->usable=s->unstable=0;
    for(unsigned j=0;j<59;j++) s->usable+=fabsf(b[j])>=.08f;
    if(s->window<ALS_WINDOW) ++s->window;
    bool verified=false;
    if(good && a->valid) {
        als_date p=a->last; als_advance(&p,60);
        verified=d.year==p.year && d.month==p.month && d.day==p.day &&
                 d.minute==p.minute && d.hour==p.hour && d.summer==p.summer;
    }
    if(good) a->last=d;
    a->valid=good;
    if(verified) {
        s->verified=1; s->estimated=0; s->good++; s->date=d; s->updated=ms;
        for(unsigned j=0;j<3;j++) {s->confidence[j]=2; s->evidence[j]=ms;}
    } else if(!s->verified) {
        /* Do not supplant verified holdover with an isolated bad frame. */
        int m=estimate(a,0,-1),h=estimate(a,1,m);
        /* While locked, withdraw an estimate that no longer survives
         * cross-checks. Loss of signal still preserves local holdover. */
        if(!good && s->estimated && s->usable>=45) {
            for(unsigned k=0;k<2;k++)
                if(s->unstable & (1u<<k)) s->confidence[k]=0;
            s->estimated=s->confidence[0]||s->confidence[1]||s->confidence[2];
        }
        als_date prev={0};
        bool date=s->window>=2 && calendar(b,&d) && calendar(a->soft[(a->frame+ALS_WINDOW-1)%ALS_WINDOW],&prev)
            && d.year==prev.year && d.month==prev.month && d.day==prev.day;
        if(!good) {
            als_date combined={0};
            if(refine(a,&m,&h,&combined) && !date) {d=combined; date=true;}
        }
        if(good || m>=0 || h>=0 || date) {
            als_date t=s->date;
            if(s->estimated || s->verified) als_advance(&t,(ms-s->updated+500)/1000);
            t.second=0;
            if(good) {m=d.minute; h=d.hour; t.summer=d.summer; date=true;}
            if(m>=0) t.minute=m;
            if(h>=0) t.hour=h;
            if(date) {t.year=d.year; t.month=d.month; t.day=d.day;}
            for(unsigned j=0;j<3;j++) if(j==0?m>=0:j==1?h>=0:date) {
                s->confidence[j]=1; s->evidence[j]=ms;
            }
            s->verified=0; s->estimated=1; s->date=t; s->updated=ms;
        }
    }
    a->search.count=0;
    a->marker_gap=false;
    a->frame++;
    memset(a->soft[a->frame%ALS_WINDOW],0,sizeof a->soft[0]);
}
/* Host replay already has the entire row and no acquisition deadlines. */
void als_finish(als_clock *a,uint32_t ms)
{
    prepare(a);
    while(a->search.count && a->search.step<SEARCH_STEPS) search_step(a);
    commit_frame(a,ms);
}
unsigned als_stored(const als_clock *a)
{
    return a->frame<ALS_WINDOW ? a->frame : ALS_WINDOW-1;
}
static void break_sequence(als_clock *a)
{
    if(a->out.window || a->out.aligned) ++a->run;
    a->out.aligned=a->valid=a->out.window=0;
    a->out.unstable=0;
    a->search.count=0;
    a->marker_gap=false;
    memset(a->soft[a->frame%ALS_WINDOW],0,sizeof a->soft[0]);
}
void als_reacquire(als_clock *a)
{
    break_sequence(a);
    memset((unsigned char*)a+offsetof(als_clock,search),0,sizeof *a - offsetof(als_clock,search));
    a->out.carrier=0;
    a->out.quality=a->out.peak=a->out.runner=a->out.offset=0;
}
void als_init(als_clock *a) {memset(a,0,sizeof *a);}
static als_iq rotate(als_iq x,als_iq y) {
    return (als_iq){x.i*y.i-x.q*y.q,x.i*y.q+x.q*y.i};
}
static als_iq osc(float hz) {
    float p=-.07853981634f*hz;
    return (als_iq){cosf(p),sinf(p)};
}
// Search 8 s of complex input within +/-8 Hz. Exclude distant mains
// sidebands. The moving phase reference then follows sub-bin drift.
static SDR_HOT bool acquire(als_clock *a) {
    float pk=0,avg=0;
    int bin=0;
    for(int f=-64;f<=64;f++) {
        als_iq step=osc(f*.125f),v={0};
        for(int j=0;j<640;j++){
            v=rotate(v,step);
            v.i+=a->history[639-j].i; v.q+=a->history[639-j].q;
        }
        float p=v.i*v.i+v.q*v.q;
        avg+=p;
        if(p>pk){ pk=p; bin=f; }
    }
    if(pk<=0 || pk*129<avg*12) return false;
    a->out.carrier=1;
    a->out.offset=bin*.125f;
    a->step=osc(a->out.offset); a->lo=(als_iq){1,0};
    a->sum=(als_iq){0,0};
    a->power=pk/(640*640);
    memset(a->history,0,sizeof a->history);
    return true;
}
static SDR_HOT void lock_position(als_clock *a) {
    int which=0; float pk=0,energy=0,second=0;
    for(int i=0;i<4800;i++) {
        float v=a->scores[i];
        if(v>pk){pk=v;which=i;}
        energy+=v*v;
    }
    for(int i=0;i<4800;i++) {
        int d=(i+4800-which)%4800;
        if(d>3 && d<4797 && a->scores[i]>second) second=a->scores[i];
    }
    a->out.quality=energy>0 ? pk/sqrtf(energy/4800) : 0;
    a->out.peak=pk; a->out.runner=second;
    if(a->out.quality<6 || pk<second*1.12f) {
        a->stable=0;
        if(++a->lost==8) break_sequence(a);
        return;
    }
    a->lost=0;
    unsigned d=(which+4800-a->prev)%4800;
    a->stable=(d<=1||d>=4799) ? a->stable+1 : 1;
    a->out.drift=d>2400?(int)d-4800:(int)d;
    a->prev=which;
    if(a->stable>=3) {
        if(a->out.aligned && (which+4800-a->offset+2)%4800>4) {
            break_sequence(a);
        }
        a->offset=which;
        a->out.aligned=1;
    }
}
static SDR_HOT void process(als_clock *a,als_iq x,bool gap,uint32_t ms) {
    if(!a->out.carrier) {
        a->history[a->fill++]=x;
        if(a->fill==640){a->fill=0;acquire(a);}
        return;
    }
    unsigned t=a->tick++,k=t%160;
    als_iq v=rotate(x,a->lo),old=a->history[k];
    a->lo=rotate(a->lo,a->step);
    a->history[k]=v;
    a->sum.i+=v.i-old.i; a->sum.q+=v.q-old.q;
    float power=(a->sum.i*a->sum.i+a->sum.q*a->sum.q)/25600;
    if(t%80==79) {
        float r=1/sqrtf(a->lo.i*a->lo.i+a->lo.q*a->lo.q);
        a->lo.i*=r; a->lo.q*=r;
        a->epoch=power<a->power*.06f ? a->epoch+1 : 0;
        if(a->epoch>=4) {
            als_reacquire(a); return;
        }
    }
    float den=160*fmaxf(power,a->power*.15f);
    a->phase[k]=(v.q*a->sum.i-v.i*a->sum.q)/den;
    a->missing[k]=gap;
    if(t<239) return;
    // Correlate the last 800 ms against the 60 possible second positions.
    // Spread over all 80 sub-second offsets, independent of host timing.
    unsigned start=t-79,ix=(start+16)%160;
    float z[64]; bool bad=false;
    for(int j=0;j<64;j++,ix=(ix+1)%160) {
        z[j]=a->phase[ix]; bad|=a->missing[ix];
    }
    if(!bad) for(int j=0;j<60;j++) {
        float dot=0;
        for(int m=0;m<64;m++) dot+=position[(j+1)%60][m]*z[m];
        unsigned u=(j*80+9600-start%4800)%4800;
        a->scores[u]+=dot;
    }
    if(t%80==79) lock_position(a);
    if(t%4800==4799) for(int j=0;j<4800;j++) a->scores[j]*=.8f;
    if(!a->out.aligned) return;
    unsigned loc=(start+a->offset)%4800;
    if(loc%80) return;
    unsigned sec=loc/80;
    if(sec==59) {
        if(a->out.window && ms-a->boundary[(a->frame-1)%ALS_WINDOW]<1000u) return;
        for(int j=0;j<80;j++) a->marker_gap|=a->missing[(start+j)%160];
        commit_frame(a,ms);
        return;
    }
    /* Coherent 400 Hz pulse detector. Match exp(i*phase)-1 against
     * the second 100 ms of the symbol, including the in-phase component.
     * The moving carrier reference spans the two seconds around the bit.
     * The position search still runs at 80 Hz. */
    static const als_iq unit[10]={
        {-0.0012497f,0.0499792f},
        {-0.0112289f,0.1494381f},
        {-0.0310876f,0.2474040f},
        {-0.0606273f,0.3428978f},
        {-0.0995529f,0.4349655f},
        {-0.1474755f,0.5226872f},
        {-0.2039162f,0.6051864f},
        {-0.2683111f,0.6816388f},
        {-0.3400169f,0.7512804f},
        {-0.4183169f,0.8134155f}
    };
    float val=0,energy=0;
    a->soft[a->frame%ALS_WINDOW][sec]=0;
    if(power<a->power*.06f) goto complete;
    /* The timing search has 12.5 ms bins, while the data pulse has
     * 2.5 ms samples. Fit the local peak and interpolate the I/Q samples
     * in the opposite direction to the offset correction. Do not mix in
     * a gap from either side of the fractional sampling point. */
    float left=a->scores[(a->offset+4799)%4800],right=a->scores[(a->offset+1)%4800];
    float curvature=2*a->scores[a->offset]-left-right;
    float delta=curvature>0 ? fminf(2.5f,fmaxf(-2.5f,2.5f*(left-right)/curvature)) : 0;
    int shift=(int)floorf(delta);
    float fraction=delta-shift;
    for(unsigned i=0;i<40;i++) {
        unsigned sample=40+i+shift;
        if(a->missing[(start+sample/5)%160] ||
           (fraction>0 && a->missing[(start+(sample+1)/5)%160])) goto complete;
        als_iq u=unit[i/10%2 ? 9-i%10 : i%10];
        if(i>=20) u.q=-u.q;
        unsigned index=((start%80)*5+sample)%400;
        als_iq y=a->pulse[index],next=a->pulse[(index+1)%400];
        y.i+=fraction*(next.i-y.i);
        y.q+=fraction*(next.q-y.q);
        float re=y.i*a->sum.i+y.q*a->sum.q;
        float im=y.q*a->sum.i-y.i*a->sum.q;
        val+=re*u.i+im*u.q;
        energy+=u.i*u.i+u.q*u.q;
    }
    /* The mean carrier is approximately 0.88 of unmodulated amplitude.
     * Re(unit)=-|unit|^2/2 cancels the halfway decision threshold. */
    float soft=.88f*val/(160*power*energy);
    a->soft[a->frame%ALS_WINDOW][sec]=fmaxf(-3,fminf(3,soft));
complete:
    if(sec==58) prepare(a);
}
void als_feed(als_clock *a,float i,float q,bool gap,uint32_t ms) {
    if(a->search.count && a->search.step<SEARCH_STEPS) search_step(a);
    if(!isfinite(i)||!isfinite(q)) gap=true;
    if(gap) i=q=0;
    if(a->out.carrier)
        a->pulse[(a->tick%80)*5+a->count]=rotate((als_iq){i,q},a->lo);
    a->acc.i+=i; a->acc.q+=q; a->erased|=gap;
    if(++a->count==5) {
        process(a,(als_iq){a->acc.i*.2f,a->acc.q*.2f},a->erased,ms);
        a->count=a->erased=0; a->acc=(als_iq){0,0};
    }
}
