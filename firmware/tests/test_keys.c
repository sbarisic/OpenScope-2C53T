#include "keys.h"
#include "power_prompt.h"
#include "pulse_flight.h"
#include "utah_teapot.h"
#include "scope_vertical.h"
#include "shared_mem.h"
#include <assert.h>
#include "theme.h"
#include <stdio.h>
#include <string.h>

/* Close switches electrically. Rows shared by two columns conduct in
 * either direction, so a connected component reads as a rectangle. */
static void matrix(void)
{
    static const unsigned map[] = {2,11,8,9, 5,4,3,13, 12,1,14,7};
    for (unsigned m = 0; m < 4096; m++) {
        uint8_t rows[3] = {m&15, (m>>4)&15, m>>8};
        uint16_t real = 0, ghost;
        for (int i = 0; i < 12; i++)
            if (m & (1u<<i)) real |= KEY(map[i]);
        for (int pass = 0; pass < 3; pass++)
            for (int c = 0; c < 3; c++)
                for (int j = 0; j < 3; j++)
                    if (rows[c] & rows[j]) rows[c] |= rows[j];
        unsigned seen = keys_matrix(rows, &ghost);
        assert(!(real & ~seen) && !(seen & ~ghost & ~real));
        if (__builtin_popcount(m) <= 2) assert(!ghost && seen == real);
    }
    for (unsigned i = 1; i <= 15; i++) for (unsigned j = 1; j <= 15; j++) {
        key_filter_t f = {0};
        unsigned a = KEY(i), b = KEY(j);
        unsigned states[] = {a, a|b, b, 0, a|b, 0};
        for (unsigned n = 0; n < 6; n++) {
            for (int k = 0; k < 9; k++) assert(!keys_filter(&f, states[n], 0));
            keys_filter(&f, states[n], 0);
            assert(f.held == states[n]);
        }
    }
    key_filter_t f = {0};
    unsigned rect = KEY(BTN_DOWN)|KEY(BTN_SELECT)|KEY(BTN_RIGHT)|KEY(BTN_MENU);
    for (int i = 0; i < 20; i++) keys_filter(&f, rect|KEY(BTN_POWER), rect);
    assert(f.held == KEY(BTN_POWER));
    for (int i = 0; i < 20; i++) keys_filter(&f, POWER_PAIR, 0);
    assert(f.held == KEY(BTN_POWER) && f.blocked == KEY(BTN_MENU));
    for (int i = 0; i < 30; i++) keys_filter(&f, i%2 ? 0 : KEY(BTN_MENU), 0);
    assert(!f.held && f.blocked);
    for (int i = 0; i < 10; i++) keys_filter(&f, 0, 0);
    assert(!f.held && !f.blocked);
}

static void gestures(void)
{
    key_state_t s = {0};
    key_policy_t p = {1, SCOPE_KEYS, TIMEBASE, RANGE};
    unsigned prm = KEY(BTN_PRM), right = KEY(BTN_RIGHT);
    assert(!keys_step(&s,p,prm,0,0,false).press);
    assert(keys_step(&s,p,prm|right,0,90,false).chord == right);
    assert(keys_wait(&s,299) == 1 && !s.guide);
    keys_step(&s,p,prm|right,0,300,true);
    assert(s.guide && keys_wait(&s,300) == 90);
    assert(keys_step(&s,p,prm|right,0,390,true).repeated == right);
    assert(keys_wait(&s,390) == 20);
    assert(!keys_step(&s,p,right,0,440,false).press && !s.guide);
    assert(!keys_step(&s,p,right,0,900,true).repeated);
    keys_step(&s,p,0,0,910,false);
    keys_step(&s,p,prm,0,1000,false);
    assert(keys_step(&s,p,0,0,1299,false).press == prm);
    keys_step(&s,p,prm,0,1300,false);
    assert(!keys_step(&s,p,0,0,1600,false).press);
    assert(keys_step(&s,p,KEY(BTN_TRIGGER)|right,0,1800,false).chord == right);
    assert(!keys_step(&s,p,KEY(BTN_TRIGGER),0,1810,false).press);
    assert(!keys_step(&s,p,0,0,1820,false).press);
    assert(!keys_step(&s,p,POWER_PAIR,KEY(BTN_DOWN),1830,false).recovery);
    keys_step(&s,p,0,0,1840,false);
    assert(keys_step(&s,p,POWER_PAIR,0,1850,false).recovery);
    const int periods[] = {0,20,50,80,100,200};
    for (int rate = 0; rate <= RANGE; rate++) {
        keys_cancel(&s,0);
        p.horizontal = rate;
        unsigned delay = rate == RANGE ? 400 : 300;
        unsigned n = UINT32_MAX-230;
        assert(keys_step(&s,p,right,0,n,false).press == right);
        assert(!keys_step(&s,p,right,0,n+delay-1,true).press);
        assert(keys_step(&s,p,right,0,n+delay,true).press == (rate ? right : 0));
        assert(keys_step(&s,p,right,0,n+delay+periods[rate],true).repeated == (rate ? right : 0));
        assert(!keys_step(&s,p,right|KEY(BTN_LEFT),0,900,true).press);
        assert(!keys_step(&s,p,right,0,1000,true).repeated);
    }
    keys_cancel(&s,0);
    keys_step(&s,p,prm|right,0,100,false);
    p.context++;
    assert(!keys_step(&s,p,prm|right,0,500,true).press && !s.guide && !s.repeat);
    assert(!keys_step(&s,p,0,0,510,false).press);
}

static void meter_gestures(void)
{
    key_policy_t meter = {1, METER_KEYS, ONCE, NAV};
    key_policy_t menu = {2, PLAIN, NAV, NAV};
    unsigned prm = KEY(BTN_PRM);
    for (unsigned i = BTN_UP; i <= BTN_RIGHT; ++i) {
        key_state_t s = {0};
        unsigned arrow = KEY(i);
        key_actions_t a = keys_step(&s,meter,prm|arrow,0,0,false);
        assert(a.press == prm && !a.chord && !a.modifier && !s.repeat);
        a = keys_step(&s,menu,prm|arrow,0,400,true);
        assert(!a.press && !a.chord && !s.guide);
        keys_step(&s,menu,prm,0,410,false);
        a = keys_step(&s,menu,prm|arrow,0,420,false);
        assert(a.press == arrow && !a.chord);
        assert(keys_step(&s,menu,prm|arrow,0,720,true).repeated == arrow);
        assert(!keys_step(&s,menu,0,0,730,false).press);
        assert(keys_step(&s,meter,prm,0,800,false).press == prm);
        assert(!keys_step(&s,meter,prm,0,1200,true).press && !s.guide);
        assert(!keys_step(&s,meter,0,0,1210,false).press);
        assert(keys_step(&s,meter,prm|KEY(BTN_POWER),0,1300,false).press == KEY(BTN_POWER));
    }
}

static void apps(void)
{
    assert(shared_mem_acquire(SHMEM_OWNER_CAN));
    assert(!shared_mem_acquire(SHMEM_OWNER_APP));
    shared_mem_release_can();
    assert(shared_mem_acquire(SHMEM_OWNER_APP));
    assert(!shared_mem_acquire(SHMEM_OWNER_TRACE));
    shared_mem_release();
    assert(shared_mem_owner()==SHMEM_OWNER_APP);
    shared_mem_release_app();
    assert(shared_mem_is_free());
    flight_t a,b;
    flight_init(&a,12);
    flight_key(&a,BTN_UP);
    b=a;
    for (int i=0;i<20;i++) flight_advance(&a,10);
    for (int i=0;i<4;i++) flight_advance(&b,50);
    assert(a.y == b.y && a.velocity == b.velocity && a.state==FLYING);
    flight_key(&a,BTN_OK);
    flight_advance(&a,500);
    assert(a.y == b.y && a.state==PAUSED);
    flight_key(&a,BTN_OK);
    a.gate[0]=(gate_t){50*256,a.y/256,false};
    flight_advance(&a,50);
    assert(a.score == 1);
    a.gate[1]=(gate_t){65*256,130,false};
    flight_advance(&a,50);
    assert(a.state==CRASH && a.score==1);
    flight_key(&a,BTN_UP);
    assert(a.score==0 && a.state==FLYING);
    uint16_t row[320];
    static teapot_t pot;
    for (unsigned ms=0;ms<=8000;ms+=50) {
        teapot_project(&pot,ms);
        for (int y=0;y<192;y++) {
            teapot_row(&pot,y,row);
            assert(row[0]==theme_get()->background && row[319]==theme_get()->background);
            if (!y || y==191) for (int x=0;x<320;x++) assert(row[x]==theme_get()->background);
            flight_row(&a,y,row);
        }
    }
    assert(pan_start(0,-1,1024,320)==0 && pan_start(700,20,1024,320)==704);
    assert(pan_start(300,-120,1024,320)==180);
}

static void menu_gestures(void)
{
    key_state_t s={0};
    key_policy_t p={KEY_MENU_BACK,PLAIN,NAV,NAV};
    uint16_t menu=KEY(BTN_MENU);
    assert(!keys_step(&s,p,menu,0,0,false).press);
    key_actions_t a=keys_step(&s,p,0,0,499,false);
    assert(a.press==menu && !a.long_menu);
    assert(!keys_step(&s,p,menu,0,600,false).press);
    assert(!keys_step(&s,p,menu,0,1099,true).press);
    a=keys_step(&s,p,menu,0,1100,true);
    assert(a.press==menu && a.long_menu);
    assert(!keys_step(&s,p,0,0,1300,false).press);
    keys_step(&s,p,menu,0,1400,false);
    a=keys_step(&s,p,POWER_PAIR,0,1500,false);
    assert(a.recovery && a.press==KEY(BTN_POWER));
    assert(!keys_step(&s,p,0,0,2100,false).press);
    keys_step(&s,p,menu,0,UINT32_MAX-249,false);
    assert(!keys_step(&s,p,menu,0,249,true).press);
    assert(keys_step(&s,p,menu,0,250,true).long_menu);
}

static bool edge_at(power_prompt_t *p, uint32_t when, uint16_t held)
{
    key_event_t e={.ms=when,.held=held};
    return power_prompt_step(p,&e,when,false);
}

static void power_gestures(void)
{
    power_prompt_t p={0};
    const uint16_t power=KEY(BTN_POWER),ok=KEY(BTN_OK),right=KEY(BTN_RIGHT);
    for (unsigned ms=0;ms<=4000;++ms) {
        p=(power_prompt_t){0};
        uint32_t start=UINT32_MAX-2000;
        assert(!edge_at(&p,start,power));
        assert(power_prompt_view(&p,start+ms)==3+ms/40);
        assert(power_prompt_step(&p,NULL,start+ms,true)==(ms==4000));
        assert(edge_at(&p,start+ms,0)==(ms==4000));
        if (ms<4000) {
            assert(power_prompt_view(&p,start+ms)==1);
            assert(!power_prompt_step(&p,NULL,start+5000,true));
            assert(!edge_at(&p,start+5010,ok) && !p.open);
        }
    }
    p=(power_prompt_t){0};
    assert(!edge_at(&p,30,power));
    assert(!edge_at(&p,100,0));
    assert(!edge_at(&p,150,right) && power_prompt_view(&p,150)==2);
    assert(!edge_at(&p,160,right|ok));
    assert(!edge_at(&p,170,ok));
    assert(!edge_at(&p,180,0));
    assert(!edge_at(&p,200,KEY(BTN_LEFT)) && !p.confirm);
    assert(!edge_at(&p,210,0));
    assert(!edge_at(&p,220,KEY(BTN_DOWN)) && p.confirm);
    assert(!edge_at(&p,230,0));
    assert(!power_prompt_step(&p,&(key_event_t){.tap=BTN_OK},245,false));
    assert(edge_at(&p,250,ok));

    p=(power_prompt_t){0};
    assert(!edge_at(&p,0,power));
    assert(!edge_at(&p,3000,0));
    assert(!edge_at(&p,3100,power));
    assert(!power_prompt_step(&p,NULL,4000,true));
    assert(!power_prompt_step(&p,NULL,7100,false));
    assert(!edge_at(&p,7101,power|right));
    assert(!power_prompt_step(&p,NULL,8100,true));
    assert(!edge_at(&p,8200,0));
    assert(!edge_at(&p,8300,KEY(BTN_MENU)) && !p.open);
    assert(!power_prompt_step(&p,&(key_event_t){.tap=BTN_POWER},9000,false));
    assert(p.open && !p.holding && !p.confirm);
    assert(!power_prompt_step(&p,NULL,13000,true));
    assert(!power_prompt_step(&p,NULL,39000,false) && !p.open);
    puts("Power dialog, cancellation, confirmation, 4 s hold and tick wrap passed");
}

int main(void)
{
    power_gestures();
    matrix();
    gestures();
    menu_gestures();
    meter_gestures();
    apps();
    puts("4096 matrices, 105 pairs both orders, gestures, repeats, apps, pool and pan passed");
}
