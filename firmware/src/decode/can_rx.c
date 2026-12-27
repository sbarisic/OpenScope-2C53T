#include "can_rx.h"
#include <string.h>

/* Time in sixteenths of a 12.5 MHz sample. The fractional rates are
 * 100000/3 and 250000/3, hence exact periods of 375 and 150 samples.
 * No per-bit float drift (even the 2 Mbit/s data period is exactly 100). */
const uint32_t cr_baud[] = {0,10000,20000,33333,50000,83333,100000,125000,250000,500000,1000000};
static const uint16_t periods[] = {0,20000,10000,6000,4000,2400,2000,1600,800,400,200};
static const uint8_t points[] = {80,75,87,70};
static const uint8_t lengths[] = {0,1,2,3,4,5,6,7,8,12,16,20,24,32,48,64};
enum field { WAIT, BASE, REQUEST, IDE, EXT_ID, EXT_REQ, FDF, RESERVED, BRS, ESI,
             DLC, DATA, CHECK15, COUNT, FD_CRC, DELIMITER, ACK, ACK_END, EOF_BITS };
enum outcome { MORE, COMPLETE, BAD_CRC, BAD_STUFF, BAD_FORM };

static inline uint32_t step(uint32_t v, unsigned bit, unsigned width, uint32_t poly)
{
    return (v << 1) ^ (((v >> (width-1)) ^ bit) & 1 ? poly : 0);
}
static inline void fd_check(cr_parser *p, unsigned bit)
{
    p->crc17 = step(p->crc17, bit, 17, 0x1685b);
    p->crc21 = step(p->crc21, bit, 21, 0x102899);
}

static inline void field(cr_parser *p, unsigned type, unsigned n)
{
    p->field = type;
    p->left = n;
    p->value = 0;
}

static void start(cr_parser *p, uint64_t ticks, unsigned period, unsigned point)
{
    memset(p,0,sizeof *p);
    p->frame.ticks = ticks;
    p->period = period;
    /* The observed edge lies between the previous and current samples.
     * Center this uncertainty before quantizing the sample instant. At
     * 2 Mbit/s one ADC tick is already 16 percent of a data bit. */
    p->next = (int32_t)(period * point / 100) - 8;
    /* ISO CAN FD seeds the highest register bit. Unlike Classical CRC-15,
     * both FD CRCs cover dynamic stuff bits and the protected count. */
    p->crc17 = 1u << 16;
    p->crc21 = 1u << 20;
    field(p,BASE,12); /* SOF followed by the first 11 identifier bits */
}

static inline void end_data(cr_parser *p)
{
    if (p->frame.flags & CR_FD) {
        field(p,COUNT,4);
        p->fixed = 1;
    } else {
        field(p,CHECK15,15);
    }
}

/* Keep the larger field transitions out of the per-bit loop. */
static __attribute__((noinline)) unsigned finish_field(cr_parser *p,unsigned data_period)
{
    cr_frame *f=&p->frame;
    unsigned x = p->value;
    switch (p->field) {
    case BASE:
        if (x > 0x7ff) return BAD_FORM;
        f->id = x;
        field(p,REQUEST,1);
        break;
    case REQUEST:
        p->request = x;
        field(p,IDE,1);
        break;
    case IDE:
        if (x && !p->request) return BAD_FORM;
        if (x) f->flags |= CR_EXT;
        field(p,x ? EXT_ID : FDF,x ? 18 : 1);
        break;
    case EXT_ID:
        f->id = (f->id<<18) | x;
        field(p,EXT_REQ,1);
        break;
    case EXT_REQ:
        p->request = x;
        field(p,FDF,1);
        break;
    case FDF:
        if (x) f->flags |= CR_FD;
        else if (p->request) f->flags |= CR_RTR;
        if (x || (f->flags & CR_EXT)) field(p,RESERVED,1);
        else field(p,DLC,4);
        break;
    case RESERVED:
        if (x) return BAD_FORM;
        if (f->flags & CR_FD) field(p,BRS,1);
        else field(p,DLC,4);
        break;
    case BRS:
        /* Switch at the sample point, not at either edge of the BRS bit.
         * The next sample is one data bit later at equal sample fractions. */
        if (x) {
            f->flags |= CR_BRS;
            p->fast = 1;
            p->period = data_period;
        }
        field(p,ESI,1);
        break;
    case ESI:
        if (x) f->flags |= CR_ESI;
        field(p,DLC,4);
        break;
    case DLC:
        f->dlc = x;
        f->len = f->flags & CR_RTR ? 0 : f->flags & CR_FD ? lengths[x] : (x>8 ? 8 : x);
        if (f->len) field(p,DATA,8);
        else end_data(p);
        break;
    case DATA:
        f->data[p->index++] = x;
        if (p->index == f->len) end_data(p);
        else field(p,DATA,8);
        break;
    case CHECK15:
        if ((p->crc15 & 0x7fff) != x) return BAD_CRC;
        field(p,DELIMITER,1);
        break;
    case COUNT: {
        static const uint8_t gray_parity[] = {0,3,6,5,12,15,10,9};
        if (gray_parity[p->stuff & 7] != x) return BAD_STUFF;
        p->width = f->len <= 16 ? 17 : 21;
        p->crc = f->len <= 16 ? p->crc17 : p->crc21;
        field(p,FD_CRC,p->width);
        p->fixed = 1;
        break;
    }
    case FD_CRC:
        if ((p->crc & ((1u<<p->width)-1)) != x) return BAD_CRC;
        field(p,DELIMITER,1);
        break;
    case DELIMITER:
        if (!x) return BAD_FORM;
        p->fast = 0;
        field(p,ACK,1);
        break;
    case ACK:
        if (!x) f->flags |= CR_ACK;
        field(p,ACK_END,1);
        break;
    case ACK_END:
        if (!x) return BAD_FORM;
        field(p,EOF_BITS,7);
        break;
    case EOF_BITS:
        return x == 127 ? COMPLETE : BAD_FORM;
    default: return BAD_FORM;
    }
    return MORE;
}

/* ISO 11898-1 frame formats. See CiA, Cyclic redundancy check in CAN
 * frames. Dynamic stuffing ends at the final FD data bit (DLC if empty).
 * The fixed bits before SBC and each group of four CRC bits are inverted
 * copies of their predecessor, excluded from the checksum. */
static inline unsigned consume(cr_parser *p, unsigned bit, unsigned data_period, bool classic)
{
    cr_frame *f = &p->frame;
    if (p->fixed) {
        p->fixed = 0;
        if (bit == p->prev) return BAD_STUFF;
        p->prev = bit;
        return MORE;
    }
    if (p->field <= CHECK15 || (p->field == DELIMITER && p->repeated == 5)) {
        /* Past FDF, Classical frames need only CRC-15. Once the FD
         * length is known, only its selected CRC covers payload and stuff. */
        bool payload=!classic && p->field==DATA && (f->flags&CR_FD);
        if (payload) {
            if (f->len<=16) p->crc17=step(p->crc17,bit,17,0x1685b);
            else p->crc21=step(p->crc21,bit,21,0x102899);
        } else if (p->field <= FDF || ((f->flags & CR_FD) && p->field < CHECK15))
            fd_check(p,bit);
        if (p->repeated == 5) {
            if (bit == p->prev) return BAD_STUFF;
            p->prev = bit;
            p->repeated = 1;
            p->stuff++;
            return MORE;
        }
        p->repeated = bit == p->prev ? p->repeated+1 : 1;
        if (p->field < CHECK15 && !payload)
            p->crc15 = step(p->crc15, bit, 15, 0x4599);
    } else if (p->field == COUNT) {
        fd_check(p,bit);
        p->repeated = 0;
    }
    p->prev = bit;
    p->value = p->value * 2u + bit;
    if (--p->left) {
        if (p->field == FD_CRC && (p->left & 3) == 1) p->fixed = 1;
        return MORE;
    }
    return finish_field(p,data_period);
}

void cr_init(cr_rx *r, unsigned rate, unsigned data_rate, unsigned point,
             cr_receive fn, void *owner)
{
    memset(r,0,sizeof *r);
    r->manual = r->rate = rate <= CR_RATES ? rate : 0;
    r->data_rate = data_rate <= 2 ? data_rate : 0;
    r->point = point >= 60 && point <= 90 ? point : 0;
    r->receive = fn;
    r->owner = owner;
}

void cr_gap(cr_rx *r, uint32_t banks)
{
    r->errors[CR_GAP]++;
    uint64_t lost = (uint64_t)banks * CR_BANK * 8;
    r->missed += lost;
    r->ticks += lost;
    r->epoch++;
    r->idle = r->candidate = r->confidence = 0;
    r->edges = 0;
    r->last = 0;
    for (unsigned i=0;i<CR_RATES;i++) r->parser[i].field = r->alt[i].field = WAIT;
}

static void accept(cr_rx *r, unsigned rate, unsigned data, cr_frame *f)
{
    if (r->swcan) {
        if (f->flags & CR_FD) return;
        f->flags |= CR_SWCAN;
    }
    f->epoch = r->epoch;
    if (!r->rate) {
        if (rate != r->candidate || f->ticks == r->pending.ticks) {
            r->candidate = rate;
            r->pending = *f;
            r->prior_data = data;
            return;
        }
        r->rate = rate;
        if (r->pending.flags & CR_BRS) r->confidence=1;
        if (r->receive) r->receive(r->owner,&r->pending);
    }
    if ((f->flags & CR_BRS) && r->confidence < 2) {
        if (r->prior_data != data) r->confidence=0;
        r->prior_data=data;
        if (++r->confidence == 2) r->confirmed_fd = data;
    }
    r->edges = r->failures = 0;
    if (r->receive) r->receive(r->owner,f);
}

static void search(cr_rx *r)
{
    r->rate = r->candidate = r->confidence = r->confirmed_fd = 0;
    r->edges = r->failures = 0;
    for (unsigned j=0;j<CR_RATES;j++) r->parser[j].field = r->alt[j].field = WAIT;
}

static inline void advance(cr_rx *r, unsigned level, unsigned n)
{
    r->last=level;
    r->ticks+=n;
    if (!level) r->idle=0;
    else if (r->idle<1000000) r->idle+=n*16;
}

static inline void reject(cr_rx *r,unsigned out)
{
    r->errors[out-BAD_CRC]++;
    if (!r->manual && ++r->failures>=8) search(r);
}

/* Process a constant-level span without iterating over idle samples.
 * Only a recessive-to-dominant edge can resynchronize a frame.
 * Limit correction to one fifth of a bit to reject large excursions. */
static void span(cr_rx *r, unsigned level, unsigned n)
{
    int32_t duration=(int32_t)n*16;
    bool falling=r->last && !level;
    if (falling && r->rate && !r->manual && ++r->edges>=1024) search(r);
    unsigned first = r->rate ? r->rate : 1;
    unsigned end = r->rate ? first : CR_RATES;
    for (unsigned rate=first;rate<=end;rate++) {
        if (r->swcan && rate!=CR_SW_NORMAL && rate!=CR_SW_FAST) continue;
        cr_parser *primary=r->parser+rate-1, *alt=r->alt+rate-1;
        unsigned data=r->data_rate ? r->data_rate : r->confirmed_fd;
        /* Until the switched rate is known, fork the parser only at BRS.
         * Both hypotheses consume the same packed span, including its
         * remaining fractional time. Count a failure only if both fail. */
        if (!primary->field && !alt->field &&
            (!falling || r->idle < 10u * periods[rate])) continue;
        unsigned point=r->point ? r->point : points[r->phase[rate-1]];
        cr_parser *p=primary;
        bool forked=false;
        for (unsigned attempt=0;attempt<2;attempt++,p=alt) {
            if (attempt && !p->field) break;
            if (!p->field) {
                /* ACK delimiter + EOF + intermission is 11 bit times. Allow
                 * one bit of margin for the passive edge and clock errors. */
                if (alt->field) continue;
                start(p,r->ticks,periods[rate],point);
            } else if (falling && !forked) {
                int32_t aim = (p->period * point)/100 - 8;
                int32_t d = aim - p->next;
                int32_t limit = p->period/5;
                if (d >= -limit && d <= limit) p->next = aim;
            }
            while (p->next < duration) {
                bool brs = p->field==BRS && !data && !attempt;
                unsigned out = consume(p,level,data==1 ? 200 : 100,false);
                if (brs && p->fast) {
                    *alt=*p;
                    alt->period=200;
                    alt->next+=200;
                    forked=true;
                }
                if (out != MORE) {
                    p->field = WAIT;
                    if (out == COMPLETE) {
                        primary->field=alt->field=WAIT;
                        accept(r,rate,attempt ? 1 : data==1 ? 1 : 2,&p->frame);
                        if (r->rate) goto done;
                    } else if (!primary->field && !alt->field) {
                        /* Only try another point at a fresh SOF, after both
                         * data-rate hypotheses failed. Keep manual timing. */
                        if (!r->point && !r->confirmed_fd && (p->frame.flags & CR_BRS))
                            r->phase[rate-1]=(r->phase[rate-1]+1)%sizeof points;
                        if (r->rate) reject(r,out);
                    }
                    break;
                }
                if (!p->fast) p->period = periods[rate];
                p->next += p->period;
            }
            p->next -= duration;
        }
    }
done:
    advance(r,level,n);
}

/* After DLC and rate selection the payload needs a single CRC.
 * At most five consecutive bit samples can have the same level.
 * A run can cross one byte boundary, never two. Hand the last payload bit
 * to consume() so it can transition to COUNT or CHECK15 mid-run.
 * Malformed stuffing and rate search stay on the general parser. */
#ifndef CR_REFERENCE
static __attribute__((noinline)) const uint8_t *payload_runs(
    cr_rx *r,cr_parser *p,unsigned rate,const uint8_t *v,const uint8_t *end)
{
    unsigned point=r->point ? r->point : points[r->phase[rate-1]];
    int period=p->period,aim=period*(int)point/100-8,limit=period/5;
    int next=p->next;
    bool fd=(p->frame.flags & CR_FD)!=0;
    bool short_crc=p->frame.len<=16;
    uint32_t crc=!fd ? p->crc15:short_crc ? p->crc17:p->crc21;
    uint32_t poly=!fd ? 0x4599:short_crc ? 0x1685b : 0x102899;
    unsigned width=!fd ? 15:short_crc ? 17 : 21;
    unsigned left=p->left,x=p->value,prev=p->prev,repeat=p->repeated;
    unsigned last=r->last,edges=r->edges,idle=r->idle;
    unsigned index=p->index,ticks=0;
    while (v<end && index<p->frame.len) {
        unsigned level=*v>>7,n=(*v&127)+1;
        int duration=n*16;
        bool fall=last && !level;
        int sample=next;
        if (fall) {
            if (!r->manual && edges>=1023) break;
            int d=aim-next;
            if (d>=-limit && d<=limit) sample=aim;
        }
        /* Leave an invalid run untouched for the normal error path. */
        if (sample<duration) {
            unsigned room=level!=prev ? 5 : 5-repeat;
            if (sample+(int)room*period<duration) break;
            if (index+1==p->frame.len && sample+((int)left-1)*period<duration) break;
        }
        if (fall && !r->manual) edges++;
        next=sample;
        while (next<duration) {
            next+=period;
            if (fd || repeat!=5) crc=step(crc,level,width,poly);
            if (repeat==5) {
                repeat=1;
                prev=level;
                p->stuff++;
                continue;
            }
            repeat=prev==level ? repeat+1 : 1;
            prev=level;
            x=(x<<1)|level;
            if (!--left) {
                p->frame.data[index++]=x;
                left=8;
                x=0;
            }
        }
        next-=duration;
        last=level;
        if (!level) idle=0;
        else if (idle<1000000) idle+=duration;
        ticks+=n;
        ++v;
    }
    p->next=next;
    if (!fd) p->crc15=crc; else if (short_crc) p->crc17=crc; else p->crc21=crc;
    p->value=x; p->left=left; p->prev=prev; p->repeated=repeat; p->index=index;
    r->last=last; r->idle=idle; r->edges=edges; r->ticks+=ticks;
    return v;
}
#endif

/* A locked Classical frame needs only one parser. Keep its sample phase,
 * period and resync limits local across runs. Rejoin the general parser at
 * the first idle, FD or rate-search boundary. The bit and field checks are
 * shared. Only a recessive FDF can introduce FD and the following reserved
 * bit must be dominant, so this run can never reach a valid BRS. */
static void feed_runs(cr_rx *r,const uint8_t *v,unsigned count)
{
    const uint8_t *end=v+count;
    while (v<end) {
        unsigned x=*v++;
        span(r,x>>7,(x&127)+1);
#ifndef CR_REFERENCE
        unsigned rate=r->rate;
        if (!rate || r->alt[rate-1].field) continue;
        cr_parser *p=&r->parser[rate-1];
        if (p->field==DATA) {
            v=payload_runs(r,p,rate,v,end);
            continue;
        }
        unsigned point=r->point ? r->point : points[r->phase[rate-1]];
        int32_t period=periods[rate],aim=period*(int)point/100-8,limit=period/5;
        while (v<end && p->field && p->field!=DATA && !(p->frame.flags & CR_FD)) {
            unsigned level=*v>>7,n=(*v&127)+1;
            int32_t duration=n*16;
            if (r->last && !level) {
                if (!r->manual) {
                    if (r->edges>=1023) break; /* span handles loss of lock */
                    r->edges++;
                }
                int32_t d=aim-p->next;
                if (d>=-limit && d<=limit) p->next=aim;
            }
            v++;
            while (p->next<duration) {
                unsigned out=consume(p,level,100,true);
                if (out!=MORE) {
                    p->field=WAIT;
                    if (out==COMPLETE) accept(r,rate,0,&p->frame);
                    else {
                        reject(r,out);
                        p->next-=duration;
                    }
                    break;
                }
                p->next+=period;
            }
            if (p->field) p->next-=duration;
            advance(r,level,n);
        }
#endif
    }
}

#ifndef CR_REFERENCE
/* Process two bit pairs (25 samples at 2 Mbit/s) per step in a
 * transition-dense FD payload. The leading falling edge must be
 * within the phase correction window. Each following 12/13-tick
 * pair lands in that same window at the next falling edge. */
static __attribute__((noinline)) unsigned pair_runs(
    cr_rx *r,cr_parser *p,unsigned rate,const uint8_t *src,unsigned pos)
{
    unsigned point=r->point ? r->point : points[r->phase[rate-1]];
    int aim=(int)point-8; /* period is 100 sixteenths of a sample */
    if (!p->prev || p->repeated==5 || p->next<aim-20 || p->next>aim+20) return pos;
    unsigned x=p->value,left=p->left;
    unsigned prev_pos=pos, index=p->index;
    unsigned width=p->frame.len>16 ? 21:17;
    uint32_t poly=width==21?0x102899:0x1685b;
    uint32_t crc=width==21?p->crc21:p->crc17;
    unsigned edges=r->edges;
    while (pos<=8*CR_BANK-32 && index+1<p->frame.len && edges<=1021) {
        uint32_t w;
        memcpy(&w,src+(pos>>3),4);
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
        w=__builtin_bswap32(w);
#endif
        w=(w<<(pos&7))>>7;
        /* Each 25-bit word is 0101 sampled at 6.25 samples/bit.
         * From left to right, the extra tick falls in run 1, 2, 3 or 4.
         * No dynamic stuff can occur here. Never consume the last byte. */
        if (w!=0x3f03f && w!=0x7f03f && w!=0x7e03f && w!=0x7e07f) break;
        for (unsigned j=0;j<2;j++)
            crc=step(step(crc,0,width,poly),1,width,poly);
        x=(x<<4)|5;
        if (left<=4) {
            unsigned extra=4-left;
            p->frame.data[index++]=x>>extra;
            left=8-extra;
            x&=(1u<<extra)-1;
        } else left-=4;
        if (!r->manual) edges+=2;
        /* The second falling edge resyncs. A 13-tick final pair
         * advances the next sample by 8 sixteenths, a 12-tick one
         * delays it by 8. This also handles a continuing high level. */
        r->idle=(w==0x7e07f ? 7:6)*16;
        p->next=aim+(w==0x7e03f || w==0x7e07f ? -8:8);
        p->repeated=1;
        pos+=25;
    }
    p->left=left;
    p->value=x;
    p->index=index;
    r->edges=edges;
    r->ticks+=pos-prev_pos;
    if (width==21) p->crc21=crc;
    else p->crc17=crc;
    return pos;
}
#endif

void cr_feed(cr_rx *r, const uint8_t *bytes, unsigned len)
{
    /* MSB first. Scan transition masks; avoid splitting a bit at each
     * byte, particularly at the slow rates. */
    unsigned run = 0, current = r->last;
    unsigned skip=0;
    for (unsigned i=0;i<len;) {
        /* One transition mask per 32 samples. memcpy permits the two-byte
         * alignment of the DMA ring and arbitrary fragments in replay. */
        uint32_t b;
        unsigned width=8;
        if (len-i>=4) {
            memcpy(&b,bytes+i,4);
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
            b=__builtin_bswap32(b);
#endif
            width=32;
        } else b=(uint32_t)bytes[i]<<24;
        uint32_t transitions=b ^ (b>>1) ^ ((uint32_t)current<<31);
        if (width==8) transitions&=0xff000000u;
        unsigned prev = skip;
        transitions &= ~0u >> skip;
        skip=0;
        while (transitions) {
            unsigned at = __builtin_clz(transitions);
            run += at-prev;
            if (run) span(r,current,run);
#ifndef CR_REFERENCE
            if (current && len==CR_BANK && r->rate && !r->alt[r->rate-1].field) {
                unsigned pos=i*8+at;
                cr_parser *p=&r->parser[r->rate-1];
                if (p->field==DATA && p->period==100 && pos<=8*CR_BANK-32) {
                    unsigned z=pair_runs(r,p,r->rate,bytes,pos);
                    if (z!=pos) {
                        /* The last sample was recessive. Keep current=1. */
                        i=z/8;
                        skip=z&7;
                        run=0;
                        break;
                    }
                }
            }
#endif
            current ^= 1;
            prev = at;
            run = 0;
            transitions ^= 0x80000000u>>at;
        }
        if (transitions) continue; /* Reload at the first unconsumed sample. */
        run += width-prev;
        if (run >= 4096) { span(r,current,run); run = 0; }
        i+=width/8;
    }
    if (run) span(r,current,run);
}

bool cr_bank(cr_rx *r, const uint8_t packet[520])
{
    /* Bank ownership changes only at clock 4160. Never splice pieces of
     * different transactions. The caller applies a sub-wrap watchdog. */
    unsigned runs=packet[7] | ((packet[6]&4u)<<6);
    /* Validate the entire encoded bank before delivering even one
     * frame. A bad count would otherwise shift every later timestamp. */
    unsigned ticks=0;
    for (unsigned i=0;i<runs;i++) ticks+=1+(packet[8+i]&127u);
    if (packet[1]!=0xc3 || packet[2]!=0x31 || packet[3]!=0xd3 ||
        (packet[6] & (r->swcan ? 0xf0 : 0xf8)) || ((packet[6]&2) ? ticks!=4096 : runs!=0)) {
        cr_gap(r,0);
        r->tagged = 0;
        return false;
    }
    uint16_t tag = packet[4] | ((uint16_t)packet[5]<<8);
    if (r->tagged) {
        uint16_t delta = tag-r->previous_tag;
        if (!delta || delta > 4096) {
            cr_gap(r,0);
            r->tagged = 0;
            return false;
        }
        if (delta > 1) cr_gap(r,delta-1);
    }
    r->previous_tag = tag;
    r->tagged = 1;
    r->clipped |= packet[6]&1;
    /* Count a burst once, even when it spans banks. Only a complete
     * accepted bank without a qualified pulse re-arms the counter. */
    if (r->swcan) {
        bool high=(packet[6]&CR_WAKE_BANK)!=0;
        if (high && !r->wake_high) r->wakes++;
        r->wake_high=high;
    }
    if (runs) feed_runs(r,packet+8,runs);
    else cr_feed(r,packet+8,CR_BANK);
    return true;
}
