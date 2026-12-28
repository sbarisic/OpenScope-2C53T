// Run the actual game task, button and command handlers with a controlled
// clock and simulated peripherals. No device I/O or flash programming.
#include "bench.h"
#include "console.h"
#include "presets.h"
#include "engine.h"
#include "keys.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool render;
static bool usb_debug_raw_write(const uint8_t *data,unsigned n);
static unsigned system_core_clock=240000000;
#include "gpu_panel.h"
static unsigned ms,key_losses,key_scans,epoch;
static bool playing,linked=true,transmit=true,drain=true,critical,refuse;
static bool pending,dma,interrupts=true;
static unsigned releases,draws;
static const char *request;
static char response[600];
static unsigned parts,last;
struct result run;
const char *const paths[PATHS]={"cpu","dma1","dma2","ram","direct","lines","baseline","compare","cube","serial","racecheck","race","islandcheck","island","islandfast","race192","race120"};
static unsigned xTaskGetTickCount(void) {return ms;}
static void vTaskDelay(unsigned delta) {ms+=delta;DWT->CYCCNT+=delta*(HZ/1000);}
static unsigned uxTaskGetStackHighWaterMark(void *unused) {(void)unused;return 2048;}
static bool usb_debug_connected(void) {return linked;}
static uint32_t usb_debug_raw_session(void) {return epoch;}
static void usb_debug_raw_counters(uint32_t *a,uint32_t *b,uint32_t *c) {*a=*b=*c=0;}
static bool usb_debug_raw_drain(void) {pending=false;return drain;}
static unsigned usb_debug_raw_read(uint8_t *buf)
{
    if (!request) return 0;
    unsigned n=strlen(request);
    assert(n<=64);
    memcpy(buf,request,n);
    request=NULL;
    return n;
}
static bool usb_debug_raw_write(const uint8_t *data,unsigned n)
{
    assert(n && strlen(response)+n<sizeof response);
    if (!transmit) return false;
    if (n==15 && !memcmp(data,"RGB565 320 240",14)) vTaskDelay(51);
    strncat(response,(const char*)data,n);
    pending=true;
    parts++;
    last=n;
    return true;
}
static unsigned battery_read_mv(void) {return critical?3290:3920;}
static bool battery_is_critical(void) {return critical;}
static void buzzer_pwm_off(void) {playing=false;}
void arcade_pwm_start(void) {playing=true;}
static void power_off(void) {abort();}
static void menu(void);
static bool begin_failure(void) {run.error=10;return false;}
bool begin_bus(void)
{
    assert(!dma);
    if (refuse) return begin_failure();
#ifdef GPU_INDEX_TEST
    index_short=index_packed=index_cycles=0;
#endif
    dma=true;
    return true;
}
void release_bus(void) {assert(dma);dma=false;releases++;}
bool draw(unsigned count)
{
    assert(count==76800 && dma);
    vTaskDelay(25);
    if (render && run.path>=CUBE_CHECK) {
        overlap=true;
        if (!present()) return false;
        assert(!draining);
        if (run.path!=CUBE_CHECK && run.path!=RACE_CHECK && run.path!=ISLAND_CHECK)
            assert(written==76800);
    } else if (run.path==RACE) {
        run.packets+=241+(run.frames?0:GPU_UPLOADS);
        if (!run.frames) run.uploads+=GPU_UPLOADS;
    }
    if (playing) for (unsigned i=0;i<200;i++) engine_sample();
    draws++;
    return true;
}

#include "play.inc"
static void menu(void) {show=false;}
#ifdef GPU_CLOCK_PROBE
#include "gpu_clock.h"
#else
static void clock_select(bool normal)
{
    assert(!dma && interrupts);
    if (system_core_clock!=(normal?240000000u:192000000u)) assert(!pending);
    system_core_clock=normal?240000000:192000000;
}
#endif
static struct {unsigned staged;} rx;
static unsigned last_update;
static void cancel_update(void) {rx.staged=0;}
static void update_command(const char *arg)
{
    if (!strcmp(arg,"info")) {answer("GPUFW1 1024 1234abcd 122880\n");return;}
    assert(!strcmp(arg,"begin"));
    rx.staged=512;
    last_update=ms;
    answer("READY\n");
}
#include "session.inc"

static void issue(const char *cmd,const char *expected)
{
    pending=false;
    response[0]=0;
    request=cmd;
    session_step(ms);
    assert(!request && !strcmp(response,expected));
}
static void step(unsigned n)
{
    for (unsigned i=0;i<n;i++) {
        pending=false;
        session_step(ms);
    }
}
#ifndef GPU_RALLY
static race drive(unsigned period,unsigned start_time)
{
    static const struct { unsigned at,keys; } sequence[]={
        {7,KEY(BTN_UP)}, {245,KEY(BTN_UP)|KEY(BTN_RIGHT)}, {392,KEY(BTN_UP)},
        {503,KEY(BTN_DOWN)|KEY(BTN_LEFT)}, {580,KEY(BTN_UP)},
        {991,KEY(BTN_UP)|KEY(BTN_LEFT)}, {1014,KEY(BTN_UP)},
        {2018,KEY(BTN_OK)}, {2064,0}, {2485,KEY(BTN_OK)}, {2520,KEY(BTN_UP)},
        {2944,KEY(BTN_DOWN)|KEY(BTN_RIGHT)}, {3110,0}
    };
    unsigned index=0;
    run.path=RACE;
    active=interactive=true;
    physics_at=start_time;
    swallowed=mask=action=synthetic=0;
    race_init(&game);
    game.mode=RACING;
    for (unsigned frame=0;frame<3500;frame+=period) {
        unsigned end=frame+period<3500?frame+period:3500;
        while (index<sizeof sequence/sizeof *sequence && sequence[index].at<=end) {
            physical_event((key_event_t){start_time+sequence[index].at,sequence[index].keys,0,0});
            index++;
        }
        advance_to(start_time+end);
    }
    assert(!mask && !action && game.mode==RACING && game.cars[0].s>0);
    return game;
}

// Model switch closures at the 1 ms scan period. The scan starts with
// one active column. Propagate through shared rows as on a diode-less
// keypad, then use the real matrix decoder, debounce and game handlers.
static key_filter_t keys;
static unsigned scan_time;
static void scan(unsigned closed,unsigned count)
{
    static const unsigned wiring[3][4]={
        {BTN_CH2,BTN_DOWN,BTN_SAVE,BTN_MENU},
        {BTN_TRIGGER,BTN_SELECT,BTN_MOVE,BTN_RIGHT},
        {BTN_LEFT,BTN_CH1,BTN_OK,BTN_AUTO}
    };
    uint8_t rows[3]={0};
    for (unsigned col=0;col<3;col++) for (unsigned row=0;row<4;row++)
        if (closed&KEY(wiring[col][row])) rows[col]|=1u<<row;
    for (unsigned via=0;via<3;via++) for (unsigned col=0;col<3;col++)
        if (rows[col]&rows[via]) rows[col]|=rows[via];
    uint16_t ghost;
    unsigned raw=keys_matrix(rows,&ghost)|(closed&(KEY(BTN_UP)|KEY(BTN_PRM)));
    for (unsigned t=0;t<count;t++) {
        scan_time++;
        if (keys_filter(&keys,raw,ghost))
            physical_event((key_event_t){scan_time,keys.held,keys.blocked,0});
    }
}
static void combinations(void)
{
    active=interactive=true;
    run=(struct result){.path=RACE};
    scan_time=physics_at=UINT32_MAX-40;
    action=synthetic=swallowed=mask=0;
    for (unsigned pedal=0;pedal<2;pedal++) for (unsigned turn=0;turn<2;turn++) {
        race_init(&game);
        game.mode=RACING;
        game.cars[0].v=20;
        unsigned both=(pedal?KEY(BTN_DOWN):KEY(BTN_UP))|(turn?KEY(BTN_RIGHT):KEY(BTN_LEFT));
        scan(both,9);
        assert(!mask && !action);
        scan(0,1);
        scan(both,100);
        assert(mask==both);
        scan(0,15);
        advance_to(scan_time);
        assert(!mask && !action && !run.aborted);
        assert(turn ? game.steer>0 : game.steer<0);
        assert(pedal ? game.cars[0].v<20 : game.cars[0].v>20);
    }
    // DOWN + RIGHT + SELECT produces a phantom MENU. The ambiguous
    // corners must never exit the game, including during key release.
    scan(KEY(BTN_DOWN)|KEY(BTN_RIGHT)|KEY(BTN_SELECT),30);
    assert(!mask && (keys.blocked&KEY(BTN_MENU)));
    scan(KEY(BTN_DOWN)|KEY(BTN_RIGHT),30);
    assert(!mask && !run.aborted);
    scan(0,10);
    assert(!keys.blocked);
    scan(KEY(BTN_MENU),10);
    assert(run.aborted);
    puts("PASS simulated keypad: debounce, throttle/brake plus steering, phantom MENU suppression");
}

#endif

// No real port. Accept one newline-delimited message at a time from the
// Python transport harness. An @ line advances simulated time locally.
static int bridge(void)
{
    char input[80];
    while (fgets(input,sizeof input,stdin)) {
        if (input[0]=='@') {
            unsigned before=ms,delta=atoi(input+1);
            assert(delta<=5000);
            while (ms-before<delta) step(1);
            puts("TICK");
        } else {
            pending=false;
            response[0]=0;
            request=input;
            session_step(ms);
            assert(!request && *response);
            fputs(response,stdout);
        }
        fflush(stdout);
    }
    return 0;
}

int main(int argc,char **argv)
{
    if (argc==2 && !strcmp(argv[1],"--bridge")) return bridge();
    if (argc==2 && !strcmp(argv[1],"--render")) {
        render=true;
        return bridge();
    }
#ifdef GPU_CLOCK_PROBE
    render=true;
    EXMC_SNWTCFG0|=0x0ff00000u;
    issue("clockregs\n","REGS 4 4 0ff00a06\n");
    issue("clocktest 240 3 6\n","CLOCKTEST 240 240000000 1 0 0 240000000\n");
    issue("clocktest 66 3 0\n","ERR\n");
    issue("clocktest 64 10 8\n","ERR\n");
    issue("clocktest 64 0 0\n","ERR\n");
    critical=true;
    issue("clocktest 62 3 0\n","ERR\n");
    critical=false;
    assert(over==0 && !dma);
    issue("clocktest 60 10 5\n","CLOCKTEST 60 120000000 1 0 0 240000000\n");
    assert(over==0);
    issue("clocktest 62 11 5\n","CLOCKTEST 62 124000000 16 0 0 240000000\n");
    issue("clocktest 64 14 0\n","CLOCKTEST 64 128000000 16 0 0 240000000\n");
    assert(over==2 && !active && !dma);
    issue("clocktest 247 3 6\n","ERR\n");
    issue("clocktest 257 3 6\n","ERR\n");
    issue("clocktest 240 3 6\n","CLOCKTEST 240 240000000 1 0 0 240000000\n");
    issue("clocktest 248 11 5\n","CLOCKTEST 248 248000000 16 0 0 240000000\n");
    issue("clocktest 256 14 0\n","CLOCKTEST 256 256000000 16 0 0 240000000\n");
    assert(over==4 && !active && !dma);
    issue("clocktest 70 3 0\n","ERR\n");
    issue("clocktest 74 3 0\n","ERR\n");
    issue("clocktest 68 3 0\n","CLOCKTEST 68 136000000 1 0 0 240000000\n");
    issue("clocktest 72 11 5\n","CLOCKTEST 72 144000000 16 0 0 240000000\n");
    assert(over==6 && !active && !dma && HZ==240000000 && crm.cfg_bit.apb1div==4);
    if (argc==2 && !strcmp(argv[1],"--crc")) {
        corrupt=true;
        issue("clocktest 256 3 0\n","ERR CRC\n");
        issue("clocktest 240 3 0\n","ERR CRC\n");
        assert(over==7 && !active && !dma && HZ==240000000);
        puts("PASS flash read failure, restore and lockout");
        return 0;
    }
    inject=1;
    issue("clocktest 72 10 5\n","CLOCKTEST 72 144000000 0 20 0 240000000\n");
    assert(over==7 && !active && !dma && HZ==240000000 && crm.cfg_bit.apb1div==4);
    issue("clocktest 64 3 1\n","ERR hardware\n");
    assert(over==7);
    puts("PASS clock transitions, bounds, injected ACK failure, restore and lockout");
    return 0;
#endif
#ifdef GPU_RALLY
    // Compare every post-composite pixel, including the first and last
    // LCD rows, after the simulated indexed SPI and asynchronous DMA path.
    render=true;
    issue("pad 4 200\n","OK\n");
    step(12);
    assert(active && interactive && run.path==ISLAND_FAST && index_enabled);
    assert(world()->driving==1 && playing);
    check_power(3500,0,false);
    physical_event((key_event_t){ms,KEY(BTN_SELECT),0,0});
    step(3);
    physical_event((key_event_t){ms,0,0,0});
    step(3);
    assert(world()->battery_warning);
    assert(world()->clock && written==WIDTH*HEIGHT);
    scene *s=&storage.gfx.scene;
    city_scene(s,world());
    for(unsigned y=0;y<HEIGHT;y+=2){
        packet row;
        uint16_t pair[WIDTH*2];
        encode_line(s,&row,y);
        assert(reference(&row,pair,atlas));
        city_pair(s,pair,y);
        assert(!memcmp(pixels+y*WIDTH,pair,sizeof pair));
    }
    issue("stop\n","OK\n");
    assert(!active && !dma && !playing);
    puts("PASS Palm Quay full HUD and scene, indexed DMA against RGB565 reference");
#else
    char exact[193];
    memset(exact,'x',sizeof exact-1);
    exact[192]=0;
    assert(answer(exact) && parts==2 && last==1 && !strcmp(exact,response));
    // A held or failed final IN must prevent a PLL transition.
    drain=false;
    issue("pad 4 200\n","OK\n");
    assert(!active && !synthetic && HZ==240000000);
    drain=true;
    issue("pad 4 200\n","OK\n");
    assert(active && interactive && run.path==ISLAND_FAST && HZ==240000000 && !run.br && game_rate==60);
#ifdef GPU_INDEX_TEST
    assert(!index_enabled);
#endif
    step(10);
    assert(!synthetic && world()->ticks && world()->x==24.5f);
    issue("pad 16384 25\n","OK\n"); // jump
    step(1);
    assert(playing && world()->vy>0);
    step(4);
    assert(!playing && !engine_underruns());
    issue("pad 128 25\n","OK\n"); // AUTO pauses
    step(4);
    unsigned old=draws,elapsed=world()->ticks;
    step(1500);
    assert(world()->paused && draws==old && world()->ticks==elapsed);
    check_power(3500,0,false);
    step(8);
    assert(world()->battery_warning && draws==old+2 && world()->ticks==elapsed);
    check_power(0,0,false);
    check_power(3589,0,false);
    step(8);
    assert(world()->battery_warning && draws==old+2);
    check_power(3600,0,false);
    step(8);
    assert(!world()->battery_warning && draws==old+4);
    check_power(0,1,false);
    assert(low_power);
    check_power(3490,0,true);
    assert(!low_power);
    issue("pad 128 25\n","OK\n");
    step(12);
    assert(!world()->paused && world()->ticks>elapsed && world()->ticks<elapsed+40);
    issue("stop\n","OK\n");
    assert(!active && !dma && HZ==240000000 && releases==1);
    // The launcher starts at 60 MHz. Exercise both slower profiles and
    // the deferred PLL restore separately.
    keypress(KEY(BTN_PRM));
    assert(game_rate==30);
    keypress(KEY(BTN_PRM));
    assert(game_rate==48);
    issue("pad 4 25\n","OK\n");
    assert(active && interactive && HZ==192000000);
    drain=false;
    issue("stop\n","OK\n");
    assert(!active && !dma && restoring && HZ==192000000);
    step(100);
    assert(restoring && HZ==192000000);
    drain=true;
    step(160);
    assert(!restoring && HZ==240000000);
    // A closed handle must not donate the command prefix or SRAM staging
    // state to a subsequent client, even if the device stayed configured.
    issue("fw begin\n","READY\n");
    assert(rx.staged && !island_valid);
    epoch+=2;
    issue("pad 2",""); assert(!rx.staged);
    epoch+=2;
    issue(" 100\n","ERR\n");
    assert(!active);
    issue("fw begin\n","READY\n");
    vTaskDelay(5001);
    step(1);
    assert(!rx.staged);
    issue("island\n","ERR\n");
    issue("pad 32768 5\n","ERR\n");
    critical=true;
    issue("run 11 1 1 5 76800\n","ERR\n");
    critical=false;
    refuse=true;
    issue("pad 4 25\n","OK\n");
    assert(!active && !dma && HZ==240000000);
    step(32);
    issue("run 11 1 1 5 76800\n","ERR\n");
    assert(!active && !dma && run.error==10);
    refuse=false;
    issue("run 11 1 10 5 76800\n","OK\n");
    assert(game.course==1 && remote && run.frames==1);
    epoch+=2;
    step(1);
    assert(run.aborted && !active && !dma);
    transmit=false;
    issue("run 11 1 2 5 76800\n","");
    assert(run.aborted && !active && !dma && !run.frames);
    transmit=true;
    // A new PC connection must leave physical gameplay alone.
    issue("pad 2 40\n","OK\n");
    step(1000);
    assert(interactive && game.mode==READY && run.frames==1);
#ifdef GPU_INDEX_TEST
    assert(index_enabled);
#endif
    check_power(3499,0,false);
    step(8);
    assert(game.battery_warning && run.frames==2);
    check_power(3600,0,false);
    step(8);
    assert(!game.battery_warning && run.frames==3);
    epoch+=2;
    issue("pad 8192 25\n","OK\n");
    step(100);
    assert(game.course==1 && interactive);
    issue("pad 16384 25\n","OK\n");
    step(150);
    assert(game.mode==RACING && playing && !engine_underruns());
    issue("pad 5120 250\n","OK\n"); // UP and LEFT
    step(8);
    assert(game.cars[0].v>0 && game.steer<-.5f);
    issue("pad 64 25\n","OK\n");
    assert(!playing && muted);
    issue("pad 512 25\n","OK\n");
    assert(!active && !dma && HZ==240000000);
    issue("pad 4 25\n","OK\n");
    step(9);
    assert(interactive && active && dma);
    critical=true;
    check_power(3290,10,false);
    step(1);
    assert(!active && !dma && !playing && HZ==240000000 && run.aborted);
    critical=false;
    check_power(3600,0,false);
    puts("PASS battery warning, hysteresis, paused HUD, critical stop and DMA release");
    // Durations are a ring, status retains the total frame count.
    run.frames=SAMPLES+5;
    for (unsigned i=0;i<run.frames;i++) run.durations[i%SAMPLES]=i;
    issue("times 0\n","5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 \n");
    issue("times 4090\n","4095 4096 4097 4098 4099 4100 \n");
    issue("times 4096\n","ERR\n");
    issue("pilot 2\n","ERR\n");
    issue("pilot 0\n","OK\n");
    check_power(3499,0,false);
    step(1);
    assert(!active && run.aborted && !playing && !dma);
    check_power(3900,0,false);
    issue("pilot 1\n","OK\n");
    step(12);
    epoch++;
    step(1);
    assert(!active && run.aborted && !playing && !dma);
    for (unsigned i=0;i<2;i++) {
        issue(i?"pilot 1\n":"pilot 0\n","OK\n");
        assert(active && run.br==1 && !interactive && !playing);
        step(4000);
        assert(!active && !run.aborted && run.frames>3400 && run.frames<3900);
        assert(game.mode==FINISHED && game.course==i && game.elapsed==(i?8802u:8363u));
        assert(!playing && !dma);
    }
    puts("PASS complete races, automatic stop, low-power and session loss");
    issue("snap 10 2\n","RGB565 320 240\n");
    assert(!active && !snapshot && run.frames==1 && game.elapsed==201);
    issue("snap 12 1\n","RGB565 320 240\n");
    assert(!active && !snapshot && run.frames==1 && world()->ticks==190);
    puts("PASS snapshot presets frozen across slow USB header");
    race base=drive(1,1000);
    for (unsigned i=2;i<=70;i++) {
        race repeat=drive(i,UINT32_MAX-272);
        assert(repeat.elapsed==base.elapsed && repeat.contacts==base.contacts);
        for (int j=0;j<4;j++) {
            assert(repeat.cars[j].x==base.cars[j].x && repeat.cars[j].s==base.cars[j].s);
            assert(repeat.cars[j].v==base.cars[j].v);
        }
    }
    printf("PASS physical input timeline, 1..70 ms frame periods, tick wrap, %u ticks\n",base.elapsed);
    combinations();
    puts("PASS sessions: USB handoff, DTR, idle, clock, staging lifetime, controls and mute");
#endif
}
