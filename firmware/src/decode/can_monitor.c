#include "can_monitor.h"
#include <string.h>
#include <limits.h>

_Static_assert(sizeof(cr_frame)==80 && sizeof(cm_row)==96,"CAN record layout");

bool cm_parse(cm_rule *rule, const char *digits)
{
    size_t n = strlen(digits);
    if (n != 3 && n != 8) return false;
    uint32_t v=0, mask=0, max=n==3 ? 0x7ff : 0x1fffffff;
    for (unsigned i=0;i<n;i++) {
        unsigned c=digits[i];
        v <<= 4;
        mask <<= 4;
        if (c=='X' || c=='x') continue;
        if (c>='0' && c<='9') v |= c-'0';
        else if ((c|32)>='a' && (c|32)<='f') v |= (c|32)-'a'+10;
        else return false;
        mask |= 15;
    }
    if (v>max) return false;
    *rule = (cm_rule){v,mask & max,n==8};
    return true;
}

bool cm_match(const cm_filter *f, const cr_frame *m)
{
    for (unsigned i=0;i<f->n;i++) {
        const cm_rule *q=f->rule+i;
        if (q->extended==!!(m->flags & CR_EXT) && (m->id & q->mask)==q->value)
            return true;
    }
    return f->n==0;
}

/* Rows never move. Hash both the identifier and IDE so an extended
 * identifier with leading zeroes cannot alias the corresponding short ID. */
static unsigned row_for(cm_session *s, const cr_frame *m)
{
    uint32_t key = m->id | ((m->flags & CR_EXT) ? (1u<<29) : 0);
    unsigned slot = (key*2654435761u)>>23;
    while (s->hash[slot]) {
        unsigned i=s->hash[slot]-1;
        cr_frame *f=&s->live[i].frame;
        if (f->id==m->id && !((f->flags^m->flags)&CR_EXT)) return i;
        slot=(slot+1)&511;
    }
    if (s->rows == CM_LIVE) return CM_LIVE;
    s->hash[slot]=s->rows+1;
    return s->rows++;
}

void cm_watch(cm_session *s, unsigned row)
{
    if (row!=s->watched) {
        memset(s->selected_change,0,sizeof s->selected_change);
        s->watched=row;
    }
}

void cm_store(void *owner, const cr_frame *m)
{
    cm_session *s=owner;
    s->total++;
    if (m->flags & CR_FD) s->fd++;
    unsigned i=row_for(s,m);
    if (i==CM_LIVE) s->untracked++;
    else {
        cm_row *r=&s->live[i];
        if (r->count && r->frame.epoch==m->epoch) {
            uint64_t dt=m->ticks-r->frame.ticks;
            r->interval=dt>UINT32_MAX ? 0 : (uint32_t)dt;
            unsigned n=m->len<r->frame.len ? m->len : r->frame.len;
            for (unsigned j=0;j<n;j++) {
                uint8_t delta=m->data[j]^r->frame.data[j];
                if (delta) {
                    r->changed |= UINT64_C(1)<<j;
                    if (s->watched==i) s->selected_change[j]|=delta;
                }
            }
        } else {
            r->changed=0;
            r->interval=0;
        }
        r->frame=*m;
        r->count++;
    }
    if (!cm_match(s->filter+CM_CAPTURE,m)) { s->filtered++; return; }
    s->history[s->head]=*m;
    s->head=(s->head+1)%CM_HISTORY;
    if (s->retained<CM_HISTORY) s->retained++;
    s->written++;
}

const cr_frame *cm_back(const cm_session *s, unsigned age)
{
    if (age>=s->retained) return NULL;
    return s->history+((s->head+CM_HISTORY-1-age)%CM_HISTORY);
}

void cm_start(cm_session *s)
{
    memset(s,0,sizeof *s);
    s->config=(cm_config){0};
    s->watched=CM_LIVE;
    cr_init(&s->rx,0,0,0,cm_store,s);
}

/* Timestamps count acquired samples only. A new segment prevents the
 * first frame after a pause from producing a fictitious update rate. */
void cm_resume(cm_session *s)
{
    cr_rx *r=&s->rx;
    uint64_t ticks=r->ticks, missed=r->missed;
    uint8_t epoch=r->epoch+1;
    uint32_t wakes=r->wakes;
    uint32_t errors[CR_ERRORS];
    memcpy(errors,r->errors,sizeof errors);
    cr_init(r,s->config.rate,s->config.data_rate,s->config.point,cm_store,s);
    r->swcan=s->config.source==CM_SWCAN;
    r->wakes=wakes;
    memcpy(r->errors,errors,sizeof errors);
    r->ticks=ticks;
    r->missed=missed;
    r->epoch=epoch;
    for(unsigned i=0;i<s->rows;i++) s->live[i].interval=0;
}
