#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "meter_interlock.h"
#include "audio_record.h"
static uint32_t t;
static guard_t g;
static guard_limits_t limits={100,50};

static void start(unsigned dest,bool qualified)
{
    gi_begin(&g,dest,limits,qualified,false,t,NULL);
}
static void sample(unsigned m,int uv,unsigned reason)
{
    t+=175;
    gi_report(&g,(guard_sample_t){t,uv,m,reason},t);
}
static void low(unsigned mode)
{
    for (unsigned i=0;i<GI_LOW_COUNT;i++) sample(mode,123,GR_OK);
}
static void check_orders(void)
{
    for (unsigned ac=0;ac<2;++ac) {
        for (unsigned m=2;m<=10;++m) {
            t=UINT32_MAX-400;
            gi_begin(&g,m,limits,true,ac,t,NULL);
            for (unsigned pass=0;pass<=gi_needs_ok(m);++pass) {
                for (unsigned j=0;j<2;++j) {
                    unsigned mode=ac^j;
                    assert(g.route==mode && g.phase==(mode ? GI_AC : GI_DC));
                    uint32_t since=g.since,epoch=g.epoch;
                    t+=2200;
                    assert(gi_wait_blank(&g,t,t)==(mode==1));
                    assert(!g.valid && !g.lows && g.since==since && g.epoch==epoch);
                    low(mode);
                }
                if (!pass && gi_needs_ok(m)) {
                    assert(g.phase==GI_CONFIRM && g.route==!ac);
                    gi_key(&g,true,t);
                }
            }
            assert(gi_authorized(&g,g.epoch,m,t));
            assert(!gi_authorized(&g,g.epoch,m,g.first_at+GI_PAIR_MS+1));
        }
        gi_begin(&g,6,limits,true,ac,t,NULL);
        low(ac);gi_tick(&g,t+GI_PAIR_MS+1);
        assert(g.phase==GI_BLOCK && g.reason==GR_STALE);
        gi_begin(&g,6,limits,true,ac,t,NULL);
        low(ac);sample(!ac,ac?-100000:50000,0);
        assert(g.phase==GI_BLOCK && g.reason==GR_HIGH);
        low(!ac);gi_key(&g,true,t);assert(g.route==ac && !g.confirmed);
    }
    gi_begin(&g,6,limits,true,true,t,NULL);
    for (unsigned i=100;i<=GI_STAGE_MS;i+=100)
        assert(gi_wait_blank(&g,t+i,t+i));
    assert(g.phase==GI_BLOCK && g.reason==GR_TIMEOUT && !g.valid);
    start(6,true);low(0);
    assert(gi_wait_blank(&g,t+GI_PAIR_MS+1,t+GI_PAIR_MS+1));
    assert(g.phase==GI_BLOCK && g.reason==GR_STALE);
}
static void settings(void)
{
    uint32_t page[64];
    memset(page,255,sizeof page);
    guard_limits_t out={100,100};
    audio_record_t a={.version=AUDIO_V1};
    for (int i=0;i<3;i++) a.data.mode[i].high=1;
    a.check=audio_checksum(&a);
    memcpy(page+6,&a,sizeof a);
    unsigned i=6+AUDIO_WORDS;
    assert(pref_scan(page,64,NULL,&out)==i && out.ac==100);
    page[i]=GUARD_V1;page[i+1]=(50u<<16)|100;
    assert(!pref_scan(page,64,NULL,&out) && out.ac==100);
    page[i+2]=guard_check(page[i+1]);
    assert(pref_scan(page,64,NULL,&out)==i+3 && out.ac==50 && out.dc==100);
    assert(pref_scan(page,i+3,NULL,&out)==i+3);
    bool enabled=true;
    assert(pref_decode(&enabled,page,64,NULL,&out) && !enabled);
    page[i]=GUARD_V2;
    page[i+1]|=0x80000000u;
    assert(!pref_decode(&enabled,page,64,NULL,&out));
    page[i+2]=guard_v2_check(page[i+1]);
    assert(pref_decode(&enabled,page,64,NULL,&out)==i+3 && enabled && out.ac==50);
    uint16_t full=0;
    page[i+3]=BATTERY_V1;
    assert(!pref_decode_all(&enabled,page,64,NULL,&out,&full) && enabled && !full);
    page[i+4]=battery_commit(3941);
    assert(pref_decode_all(&enabled,page,64,NULL,&out,&full)==i+5 && full==3941 && enabled);
    page[i+5]=BATTERY_V1;
    page[i+6]=battery_commit(3600);
    assert(!pref_decode_all(&enabled,page,64,NULL,&out,&full) && full==3941);
    page[i+6]=battery_commit(4100)^1;
    assert(!pref_decode_all(&enabled,page,64,NULL,&out,&full) && full==3941);
    page[i+6]=battery_commit(0);
    assert(pref_decode_all(&enabled,page,64,NULL,&out,&full)==i+7 && !full && enabled);
    assert(audio_scan(page,64,NULL)==i+7 && out.ac==50 && out.dc==100);
    uint32_t menus[PREF_COUNT]={UINT32_MAX,UINT32_MAX};
    unsigned j=i+7;
    assert(j+9<64);
    for (unsigned k=0;k<3;k++,j+=3) {
        unsigned id=k%2;
        page[j]=MENU_V1+id;page[j+1]=k;
        assert(!pref_decode_page(menus,&enabled,page,64,NULL,&out,&full));
        page[j+2]=menu_check(id,k);
        assert(pref_decode_page(menus,&enabled,page,64,NULL,&out,&full)==j+3);
        assert(enabled && out.ac==50 && out.dc==100 && !full && menus[id]==k);
    }
    assert(menus[PREF_SCOPE]==2 && menus[PREF_RADIO]==1);
    page[j-1]^=1;
    assert(!pref_decode_page(menus,&enabled,page,64,NULL,&out,&full));
    memset(page+i+7,255,(j-i-7)*sizeof *page);
    assert(!menu_valid(PREF_RADIO,10) && !menu_valid(PREF_SCOPE,7<<2));
    for (unsigned j=i+3;j<i+7;j++) page[j]=UINT32_MAX;
    page[i+1]^=0x80000000u;
    assert(!pref_decode(&enabled,page,64,NULL,&out));
    page[i]=GUARD_V1;
    page[i+1]=0;page[i+2]=guard_check(0);
    assert(!pref_scan(page,64,NULL,&out));
    page[i]=123;
    assert(!pref_scan(page,64,NULL,&out));
}
int main(void)
{
    settings();
    check_orders();
    for(unsigned remote=0;remote<2;remote++) for(unsigned source=0;source<11;source++)
        for(unsigned dest=0;dest<11;dest++) {
            guard_sample_t v={t,0,source,GR_OK};
            gi_begin(&g,dest,limits,false,true,t,&v);
            g.remote=remote;
            if(dest<2) {assert(g.phase==GI_APPLY);continue;}
            low(1);low(0);
            if(g.phase==GI_CONFIRM) {gi_key(&g,true,t);low(1);low(0);}
            assert(g.phase==GI_BLOCK && g.reason==GR_UNTESTED);
            assert(!gi_authorized(&g,g.epoch,dest,t));
        }
    assert(gi_ok_edge(1,UINT32_MAX,0,2,2,2,false));
    assert(!gi_ok_edge(1,1,0,2,2,2,false));
    assert(!gi_ok_edge(2,1,2,2,2,2,false));
    assert(!gi_ok_edge(2,1,0,6,2,2,false));
    assert(!gi_ok_edge(2,1,0,2,2,2,true));
    assert(!gi_ok_edge(2,1,0,2,0,2,false));
    t=UINT32_MAX-400;
    for (unsigned src=0;src<11;src++) for (unsigned dest=0;dest<11;dest++) {
        assert(gi_restore(src)==(src==1));
        guard_sample_t live={t,0,src,GR_OK};
        gi_begin(&g,dest,limits,true,false,t,&live);
        uint32_t old=g.epoch;
        assert(!gi_authorized(&g,old,dest,t));
        if (dest<2) {assert(g.phase==GI_APPLY);continue;}
        assert(g.phase==GI_DC);
        low(0);assert(g.phase==GI_AC && !gi_authorized(&g,g.epoch,dest,t));
        low(1);
        if (gi_needs_ok(dest)) {
            assert(g.phase==GI_CONFIRM);
            gi_key(&g,false,t);assert(g.phase==GI_CONFIRM);
            gi_key(&g,true,t);assert(g.phase==GI_DC && g.confirmed);
            low(0);low(1);
        }
        assert(g.phase==GI_APPLY && gi_authorized(&g,g.epoch,dest,t));
        assert(!gi_authorized(&g,old,dest,t) && !gi_authorized(&g,g.epoch,dest,t+GI_PAIR_MS+1));
        assert(!gi_authorized(&g,g.epoch,dest==3?4:3,t));
        gi_cancel(&g,GR_CANCEL,t);
        assert(g.phase==GI_RECOVER && !gi_authorized(&g,g.epoch,dest,t));
        gi_applied(&g,true,t);
        assert(g.phase==GI_IDLE && g.route==0);
    }
    for (unsigned dest=2;dest<11;dest++) {
        start(dest,false);low(0);low(1);
        if (g.phase==GI_CONFIRM) {gi_key(&g,true,t);low(0);low(1);}
        assert(g.phase==GI_BLOCK && g.reason==GR_UNTESTED);
        assert(!gi_authorized(&g,g.epoch,dest,t));
        start(dest,true);
        sample(0,-100000,0); assert(g.phase==GI_BLOCK && g.reason==GR_HIGH);
        sample(0,80000,0);assert(!g.lows);
        low(0);assert(g.phase==GI_RETRY);
        gi_key(&g,true,t);assert(!g.confirmed && g.phase==GI_DC);
        low(0);sample(1,50000,0);assert(g.phase==GI_BLOCK);
        low(1);gi_tick(&g,t+601);assert(g.phase==GI_BLOCK && g.reason==GR_STALE);
    }
    for (unsigned r=GR_OVERLOAD;r<=GR_LOSS;r++) {
        start(6,true);sample(0,0,r);assert(g.phase==GI_BLOCK && g.reason==r);
    }
    guard_sample_t live={t,-120000,0,0};
    gi_begin(&g,6,limits,true,false,t,&live);assert(g.phase==GI_BLOCK);
    start(6,true);sample(1,0,0);assert(!g.lows);
    sample(0,99999,0);
    gi_report(&g,(guard_sample_t){t,0,0,0},t);assert(g.lows==1);
    gi_tick(&g,t+GI_STAGE_MS);assert(g.phase==GI_BLOCK && g.reason==GR_TIMEOUT);
    start(2,true);low(0);low(1);gi_key(&g,true,t+GI_PROMPT_MS);
    assert(g.phase==GI_RECOVER);gi_applied(&g,false,t);assert(g.phase==GI_FAULT);
    start(7,true);low(0);gi_tick(&g,t+GI_PAIR_MS+1);assert(g.phase==GI_BLOCK);
    puts("PASS interlock: 121 mode pairs, polarity, timing, boundaries, retry, confirmation and settings");
}
