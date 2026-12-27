#include "presenter.h"
#include <string.h>

/* DWT at 240 MHz, differences valid across rollover. Deadlines advance from
 * the previous deadline, never from completion. No catch-up bursts. */
void present_init(present_clock_t *c,uint32_t now)
{
    *c=(present_clock_t){.next=now,.period=PRESENT_PERIOD,.divisor=1,.initialized=true};
}

bool present_step(present_clock_t *c,uint32_t now,uint32_t *skips)
{
    *skips=0;
    if ((int32_t)(now-c->next)<0) return false;
    uint32_t step=c->period*c->divisor;
    *skips=(now-c->next)/step;
    c->next+=(*skips+1)*step;
    c->start=now;
    /* Start about 1/8 scan before wrap. If preempted through that
     * lead-in, skip this opportunity rather than racing the panel.
     * Always let commands through (the caller handles them separately). */
    if (c->locked && now-(c->next-step)>c->period/8) {
        ++*skips;
        return false;
    }
    return true;
}

void present_feedback(present_clock_t *c,uint32_t cost,bool quality)
{
    uint32_t budget=c->period*c->divisor;
    if (!quality) {
        c->divisor=1;
        c->misses=c->window=0;
        return;
    }
    if (cost>budget && ++c->misses>=3 && c->divisor<3) {
        ++c->divisor;
        c->misses=c->window=0;
        c->guard=c->start;
    }
    if (++c->window>=60) c->window=c->misses=0;
    if (c->divisor>1) {
        if (cost>3*(budget-c->period)/4) c->guard=c->start;
        if (c->start-c->guard>=480000000u) {
            --c->divisor;
            c->guard=c->start;
            c->misses=c->window=0;
        }
    }
}

/* Calibrate from the time between two line reads, even when painting
 * hid the exact rollover. Within a sweep, accumulate the total distance
 * and elapsed time so a short, quantized interval gets little weight.
 * Across sweeps, remove the signed change of line position from dt.
 * One and two sweeps are distinguishable by their line counts. A
 * two-sweep interval must fit 636..840 lines, below three times 318. */
static void scan_probe(present_clock_t *c,uint32_t now,uint32_t dt,uint16_t line)
{
    if (dt>12*PRESENT_PERIOD) {
        c->good=0;
        c->have_anchor=false;
        c->probe_lines=c->probe_ticks=0;
        return;
    }
    if (dt<2400000u && line>c->line+5u) {
        unsigned distance=line-c->line;
        if (dt>=7000u*distance && dt<=17000u*distance) {
            c->probe_ticks+=dt;
            c->probe_lines+=distance;
        }
    }
    if (c->probe_lines<96u) return;
    unsigned slope=(c->probe_ticks+c->probe_lines/2)/c->probe_lines;
    /* A 1 ms polling interval gives many samples within one sweep.
     * Compare similar phases a sweep apart instead of extrapolating
     * nearly the entire period from one short interval at rollover.
     * Sparse reads across long paints still use the adjacent pair. */
    unsigned prev=c->line;
    if (dt<2400000u) {
        if (!c->have_anchor) {
            c->anchor_tick=now;
            c->anchor_line=line;
            c->have_anchor=true;
            return;
        }
        dt=now-c->anchor_tick;
        prev=c->anchor_line;
        if (dt<2600000u || (dt<5200000u && (line>prev+48u || prev>line+48u))) return;
        c->anchor_tick=now;
        c->anchor_line=line;
    } else c->have_anchor=false;
    int32_t elapsed=(int32_t)dt+((int)prev-line)*(int)slope;
    if (elapsed>=6000000 && elapsed<=10400000) elapsed=(elapsed+1)/2;
    if (elapsed<3000000 || elapsed>5200000) return;
    uint32_t per=(uint32_t)elapsed;
    unsigned lines=(per+slope/2)/slope;
    if (lines<318 || lines>420 || line>lines+6u || prev>lines+6u) return;
    if (c->good && (per<=c->probe_period-c->probe_period/20 ||
                    per>=c->probe_period+c->probe_period/20)) c->good=0;
    c->probe_period=c->good ? (c->probe_period*3+per)/4 : per;
    /* Keep timer pacing until the eight-sample median is valid. */
    unsigned i=c->good;
    while (i && c->samples[i-1]>per) {
        c->samples[i]=c->samples[i-1];
        --i;
    }
    c->samples[i]=per;
    if (++c->good==8) {
        c->period=(c->samples[3]+c->samples[4])/2;
        c->jitter=c->samples[7]-c->samples[0];
        c->lines=(uint16_t)((c->period+slope/2)/slope);
        c->locked=true;
        c->next=now-line*c->period/c->lines+c->period-c->period/8;
    }
}

/* GSCAN counts from vertical sync and includes porch lines (ST7789V
 * section 9.1.36). Never assume that the 240 logical rows are scan lines.
 * Estimate line count from the slope between samples within a sweep. */
bool present_scan(present_clock_t *c,uint32_t now,uint16_t line)
{
    if (line>=512) return false;
    if (c->have_line) {
        uint32_t dt=now-c->last;
        /* A busy paint can finish exactly one scan later, even several
         * times in succession. A repeated count is only evidence of a
         * stall when the samples also differ in phase. */
        if (line==c->line && now-c->seen>480000u) {
            uint32_t phase=dt%c->period;
            if (now-c->seen>c->period*4u) return false;
            if (c->locked) {
                if (phase>60000u && phase<c->period-60000u) return false;
            } else {
                /* During calibration a long paint can hide one or two
                 * complete sweeps. Never accept a stationary panel. */
                if (!c->probe_lines || dt<3000000u || dt>10400000u ||
                    (dt>5200000u && dt<6000000u)) return false;
            }
        }
        if (line!=c->line) c->seen=now;
        if (c->locked) {
            uint32_t relative=dt%c->period;
            int predicted=(int)((relative*c->lines+c->period/2)/c->period);
            int err=(int)line-c->line-predicted;
            while (err < -(int)c->lines/2) err+=c->lines;
            while (err > (int)c->lines/2) err-=c->lines;
            if (err>14 || err< -14 || line>c->lines+6u) return false;
            /* Nudge the next deadline, never restart an active transfer. */
            int32_t phase=(int32_t)(now-(uint32_t)line*c->period/c->lines-c->period/8-c->next);
            phase%=(int32_t)c->period;
            if (phase>(int32_t)c->period/2) phase-=c->period;
            if (phase< -(int32_t)c->period/2) phase+=c->period;
            c->next+=phase/2;
        } else scan_probe(c,now,dt,line);
    } else c->seen=now;
    c->have_line=true;
    c->last=now;
    c->line=line;
    return true;
}

/* Keep the last good phase through a single interrupted read. A
 * second bad sample, a long absence or a failed initial probe still
 * requires timer pacing. Invalid readings never steer the deadline. */
bool present_observe(present_clock_t *c,uint32_t now,uint16_t line,bool delayed)
{
    if (!delayed && present_scan(c,now,line)) {
        c->suspect=false;
        return true;
    }
    if (!c->locked) return delayed;
    if (c->suspect || now-c->last>2*c->period) return false;
    c->suspect=true;
    return true;
}

uint32_t present_rows(present_view_t *v,uint32_t key,unsigned first,unsigned selected)
{
    uint32_t mask=UINT32_MAX;
    if (v->valid && v->view==key && v->first==first && v->selected<32 && selected<32)
        mask=(1u<<selected)|(1u<<v->selected);
    *v=(present_view_t){key,selected,first,true};
    return mask;
}

bool present_clip(present_rect_t *r,uint16_t bottom)
{
    if (r->x>=DISPLAY_W || r->y>=bottom || !r->w || !r->h) return false;
    if (r->w>DISPLAY_W-r->x) r->w=DISPLAY_W-r->x;
    if (r->h>bottom-r->y) r->h=bottom-r->y;
    return true;
}
uint32_t present_bucket(uint32_t cycles)
{
    static const uint16_t ms[]={1,2,4,6,8,12,16,17,25,34,50};
    unsigned i=0;
    while (i<11 && cycles>ms[i]*240000u) ++i;
    return i;
}

void envelope_add(envelope_t *e,unsigned ch,unsigned x,uint16_t lo,uint16_t hi)
{
    uint16_t *p=e->bound[ch][x];
    if (!e->valid || lo<p[0]) p[0]=lo;
    if (!e->valid || hi>p[1]) p[1]=hi;
}

/* Two independent hits per pixel. The display consumes only a detached
 * bank. The producer owns the other one until the next index exchange.
 * The split-band time view can use a packed nibble per pixel: both
 * channels get two intensity bits even at an overlapping point. */
void history_hit(trace_history_t *h,unsigned bank,unsigned ch,unsigned x,unsigned y)
{
    if (y>=TRACE_H || x>=DISPLAY_W) return;
    unsigned p=x*TRACE_H+y;
    h->hits[bank][p>>2]|=(uint8_t)(1u<<(2*(p&3)+ch));
}
void history_apply(trace_history_t *h,unsigned bank,unsigned fade)
{
    _Static_assert(TRACE_H%4==0 && TRACE_H<=256,"damage mask capacity");
    memset(h->changed,0,sizeof h->changed);
    for (unsigned i=0;i<HIT_BYTES;++i) {
        unsigned hit=h->hits[bank][i];
        uint8_t *q=h->fade+2*i;
        if (!hit && (!fade || (!q[0] && !q[1]))) continue;
        h->hits[bank][i]=0;
        for (unsigned b=0;b<2;++b) {
            unsigned out=0,old=q[b];
            for (unsigned k=0;k<8;k+=2) {
                unsigned v=(old>>k)&3;
                out|=((hit&1)?3u:(v>fade?v-fade:0u))<<k;
                hit>>=1;
            }
            if (out!=old)
                h->changed[i/(TRACE_H/4)][(i%(TRACE_H/4))/32] |=
                    1u<<((i%(TRACE_H/4))%32);
            q[b]=(uint8_t)out;
        }
    }
}
unsigned history_level(const trace_history_t *h,unsigned ch,unsigned x,unsigned y)
{
    unsigned p=x*TRACE_H+y;
    return (h->fade[p>>1]>>(4*(p&1)+2*ch))&3u;
}
