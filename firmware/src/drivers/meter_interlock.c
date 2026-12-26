#include "meter_interlock.h"

/* Deadlines and margins are provisional until both ranges have been
 * characterized on a reference source. No elapsed time grants access. */
static void enter(guard_t *g,uint8_t phase,uint8_t route,uint8_t reason,uint32_t now)
{
    g->phase=phase;
    g->route=route;
    g->since=now;
    g->reason=reason;
    g->lows=0;
    ++g->epoch;
}

static void block(guard_t *g,uint8_t reason,uint32_t now)
{
    g->confirmed=false;
    if (reason!=GR_HIGH && reason!=GR_UNTESTED) g->valid=false;
    if (g->phase==GI_BLOCK && g->reason==reason) {
        g->lows=0;
        return;
    }
    enter(g,GI_BLOCK,gi_restore(g->route),reason,now);
}

void gi_cancel(guard_t *g,uint8_t reason,uint32_t now)
{
    g->confirmed=g->valid=false;
    enter(g,GI_RECOVER,0,reason,now);
}

static uint32_t magnitude(int32_t v) {return v<0 ? 0u-(uint32_t)v : (uint32_t)v;}
static uint32_t limit(const guard_t *g,unsigned m)
{
    return 1000u*(m==1 ? g->limit.ac : g->limit.dc);
}

static void check_voltage(guard_t *g,bool ac,uint32_t now)
{
    g->valid=false;
    enter(g,ac ? GI_AC : GI_DC,ac ? 1 : 0,GR_OK,now);
}
static bool second_check(const guard_t *g)
{
    return g->phase==(g->ac_first ? GI_DC : GI_AC);
}

void gi_direct(guard_t *g,uint8_t target,uint32_t now)
{
    *g=(guard_t){.epoch=g->epoch,.target=target,.measured=GI_NONE,.unchecked=true};
    if (target>=11) gi_cancel(g,GR_INVALID,now);
    else if (gi_needs_ok(target)) enter(g,GI_CONFIRM,0,GR_OK,now);
    else enter(g,GI_APPLY,target,GR_OK,now);
}

void gi_begin(guard_t *g,uint8_t target,guard_limits_t l,bool qualified,bool ac_first,
              uint32_t now,const guard_sample_t *live)
{
    *g=(guard_t){.epoch=g->epoch,.limit=l,.qualified=qualified,
                 .target=target,.measured=GI_NONE,.ac_first=ac_first};
    if (target>=11 || !gi_limits_ok(l)) {gi_cancel(g,GR_INVALID,now);return;}
    if (target<2) {enter(g,GI_APPLY,target,GR_OK,now);return;}
    check_voltage(g,g->ac_first,now);
    /* A cached reading may veto but cannot satisfy either fresh check. */
    if (live && live->mode<2 && now-live->tick<=GI_SAMPLE_MS &&
        (live->reason || magnitude(live->uv)>=limit(g,live->mode))) {
        g->measured=g->route=live->mode;
        g->valid=!live->reason;
        g->last=live->tick;
        g->uv=live->uv;
        block(g,live->reason ? live->reason : GR_HIGH,now);
    }
}

bool gi_authorized(const guard_t *g,uint32_t epoch,uint8_t mode,uint32_t now)
{
    return g->epoch==epoch && g->phase==GI_APPLY && (g->unchecked || g->qualified) &&
           mode==g->target && mode>=2 && mode<11 && mode==g->route &&
           (!gi_needs_ok(mode) || g->confirmed) &&
           (g->unchecked ? now-g->since<GI_STAGE_MS :
            (now-g->first_at<=GI_PAIR_MS && now-g->last<=GI_PAIR_MS));
}

void gi_applied(guard_t *g,bool ok,uint32_t now)
{
    if (g->phase!=GI_APPLY && g->phase!=GI_RECOVER) return;
    if (ok) {
        g->valid=false;
        enter(g,GI_IDLE,g->route,g->reason,now);
    }
    else if (g->phase==GI_RECOVER) enter(g,GI_FAULT,0,GR_ROUTE,now);
    else gi_cancel(g,GR_ROUTE,now);
}

void gi_tick(guard_t *g,uint32_t now)
{
    uint32_t elapsed=now-g->since;
    switch (g->phase) {
    case GI_DC: case GI_AC:
        if (elapsed>=GI_STAGE_MS) block(g,GR_TIMEOUT,now);
        else if (second_check(g) && now-g->first_at>GI_PAIR_MS) block(g,GR_STALE,now);
        break;
    case GI_APPLY: case GI_RECOVER:
        if (elapsed>=GI_STAGE_MS) gi_applied(g,false,now);
        break;
    case GI_CONFIRM:
        if (elapsed>=GI_PROMPT_MS) gi_cancel(g,GR_TIMEOUT,now);
        break;
    case GI_RETRY: case GI_BLOCK:
        if ((g->valid || g->lows) && now-g->last>GI_SAMPLE_MS) block(g,GR_STALE,now);
        break;
    default: break;
    }
}

bool gi_wait_blank(guard_t *g,uint32_t received,uint32_t now)
{
    if (g->phase!=GI_AC || g->valid || g->lows || now-received>GI_SAMPLE_MS ||
        (int32_t)(received-g->since)<=0) return false;
    /* Do not refresh either deadline or issue any new selector command. */
    gi_tick(g,now);
    return true;
}

void gi_report(guard_t *g,guard_sample_t s,uint32_t now)
{
    uint8_t phase=g->phase;
    gi_tick(g,now);
    if (g->unchecked || phase!=g->phase || (phase!=GI_DC && phase!=GI_AC &&
        phase!=GI_BLOCK && phase!=GI_RETRY && phase!=GI_CONFIRM)) return;
    if (s.mode!=g->route || s.mode>1 || (int32_t)(s.tick-g->since)<=0) return;
    if (s.reason || now-s.tick>GI_SAMPLE_MS) {
        block(g,s.reason ? s.reason : GR_STALE,now);
        return;
    }
    if (g->valid && (int32_t)(s.tick-g->last)<=0) return;
    if (g->lows && s.tick-g->last>GI_SAMPLE_MS) {block(g,GR_LOSS,now);return;}
    g->uv=s.uv;
    g->measured=s.mode;
    g->last=s.tick;
    g->valid=true;
    uint32_t cap=limit(g,s.mode),v=magnitude(s.uv);
    if (v>=cap) {
        if (phase!=GI_BLOCK || g->reason!=GR_HIGH) block(g,GR_HIGH,now);
        g->lows=0;
        return;
    }
    if (phase==GI_CONFIRM) return;
    if (phase==GI_BLOCK || phase==GI_RETRY) {
        if (g->reason==GR_UNTESTED) return;
        if (v>=cap*8/10) {
            g->lows=0;
            if (phase==GI_RETRY) block(g,GR_HIGH,now);
        } else if (phase==GI_BLOCK && ++g->lows>=GI_LOW_COUNT)
            enter(g,GI_RETRY,s.mode,g->reason,now);
        return;
    }
    if (++g->lows<GI_LOW_COUNT) return;
    if (!second_check(g)) {
        g->first_at=s.tick;
        check_voltage(g,!g->ac_first,now);
    } else if (gi_needs_ok(g->target) && !g->confirmed)
        enter(g,GI_CONFIRM,s.mode,GR_OK,now);
    else if (!g->qualified) block(g,GR_UNTESTED,now);
    else enter(g,GI_APPLY,g->target,GR_OK,now);
}

void gi_key(guard_t *g,bool physical_ok,uint32_t now)
{
    if (!physical_ok) return;
    gi_tick(g,now);
    if (g->phase!=GI_RETRY && g->phase!=GI_CONFIRM) return;
    g->confirmed=g->phase==GI_CONFIRM;
    if (g->unchecked && g->confirmed) {
        enter(g,GI_APPLY,g->target,GR_OK,now);
        return;
    }
    check_voltage(g,g->ac_first,now);
}
