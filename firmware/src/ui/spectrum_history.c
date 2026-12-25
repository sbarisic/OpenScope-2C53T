#include "spectrum_history.h"

/* Match the live left-edge bin convention. Include the right endpoint and
 * duplicate the nearest left bin only when zoom exceeds one column/bin. */
void spectrum_max(float *dst,const float *db,unsigned lo,unsigned hi,bool reset)
{
    unsigned b=lo;
    for (unsigned x=0;x<SPEC_W;x++) {
        unsigned end=lo+(x+1)*(hi-lo)/SPEC_W;
        float v=db[b];
        for (unsigned j=b+1;j<end+(x==SPEC_W-1);j++)
            if (db[j]>v) v=db[j];
        if (reset || v>dst[x]) dst[x]=v;
        b=end;
    }
}

void peak_add(peak_history_t *p,uint32_t ms,const float *db,unsigned lo,unsigned hi)
{
    uint32_t epoch=ms/100;
    unsigned slot=epoch%PEAK_N;
    bool reset=!(p->valid&(1u<<slot)) || p->epoch[slot]!=epoch;
    spectrum_max(p->db[slot],db,lo,hi,reset);
    p->epoch[slot]=epoch;
    p->valid|=1u<<slot;
}

unsigned peak_at(const peak_history_t *p,uint32_t ms,unsigned x,float *level)
{
    unsigned best=0;
    for (unsigned i=0;i<PEAK_N;i++) {
        if (!(p->valid&(1u<<i))) continue;
        unsigned age=(ms-p->epoch[i]*100u)/100u;
        if (age>=PEAK_N) continue;
        float v=p->db[i][x];
        if (!best || v>*level || (v==*level && PEAK_N-age>best)) {
            best=PEAK_N-age;
            *level=v;
        }
    }
    return best;
}

/* dt is unsigned running time in ms. Carry the numerator remainder so
 * even 10 s / 56 never accumulates a truncation error. Caller sets span
 * in milliseconds. One missing sample never changes the row geometry. */
void wf_advance(wf_clock_t *w,uint32_t dt,bool acquired,bool analyzed)
{
    if (!w->started) {
        w->started=true;
        if (!w->group) w->group=1;
        w->count=1;
        w->row[0]=(wf_interval_t){w->group,0,w->group,WF_GAP};
    }
    if (dt>w->span*2) {
        /* Bound work after a long interruption. All former rows expired. */
        dt=w->span*2;
    }
    unsigned n=w->remainder+dt*WF_N;
    w->base+=n/w->span;
    w->remainder=n%w->span;
    w->window+=dt;
    wf_interval_t *r=&w->row[w->head];
    while ((int32_t)(w->base-r->end)>=0) {
        uint32_t start=r->end;
        ++w->events;
        if (r->kind==WF_GAP) ++w->gaps;
        if (r->kind==WF_UNKNOWN) ++w->unknown;
        if (w->window>=1000) {
            unsigned next=w->group;
            unsigned capacity=w->samples*w->span*w->group;
            unsigned needed=WF_N*w->window;
            if (capacity<needed*9/10 && next<32) next*=2;
            if (capacity>needed*21/10 && next>1) next/=2;
            if (next==w->candidate) w->group=next;
            w->candidate=next;
            w->samples=w->window=0;
        }
        w->head=(w->head+1)%WF_N;
        if (w->count<WF_N) ++w->count;
        r=&w->row[w->head];
        *r=(wf_interval_t){start+w->group,0,w->group,w->uncertain?WF_UNKNOWN:WF_GAP};
    }
    if (acquired && r->kind==WF_GAP) r->kind=WF_UNKNOWN;
    if (analyzed) ++w->samples;
}

bool wf_add(wf_clock_t *w,wf_pixels_t pixels,const float *db,unsigned lo,unsigned hi,
            float reference,float range)
{
    wf_interval_t *r=&w->row[w->head];
    bool first=r->kind!=WF_DATA;
    spectrum_max(w->maximum,db,lo,hi,first);
    r->kind=WF_DATA;
    r->reference=reference;
    bool changed=first;
    for (unsigned x=0;x<SPEC_W;x++) {
        float v=(reference-w->maximum[x])/range;
        uint8_t c=v<=0 ? 0 : v>=1 ? 255 : (uint8_t)(v*255);
        if (pixels[w->head][x]!=c) changed=true;
        pixels[w->head][x]=c;
    }
    return changed;
}
