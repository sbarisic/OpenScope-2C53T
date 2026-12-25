#ifdef METER_LOG
#include "meter_log.h"
#include "meter_interlock.h"
#ifndef METER_LOG_TEST
#include "FreeRTOS.h"
#include "task.h"
#include "ui.h"
#include "fpga.h"
#include "meter_autoselect.h"
#include "esp_comm.h"
#endif
#include <string.h>

/* One publication sequence orders data and edge events without racing two
 * host cursors. The short critical section only copies fixed-size records.
 * Never call USB or change the analogue front end inside the lock. */
enum { CAPACITY=64, BATCH=8, HEADER=32, WIDTH=20, INACTIVE=255 };
enum { READY=1, FAST=2, HELD=4, BUSY=8, CLOSED=16 };
enum { IDLE, QUEUED, APPLYING, CONFIRMED, REJECTED, FAILED };
typedef struct {
    uint32_t seq, tick, generation;
    int32_t detail;
    uint8_t mode, kind, unit, decimals;
} entry_t;
_Static_assert(sizeof(entry_t)==WIDTH,"meter history budget");
static entry_t history[CAPACITY];
static uint32_t next, available, generation, cookie, request, expected, requested_at;
static uint32_t last_poll;
static uint8_t mode=INACTIVE, flags, result, target=INACTIVE;
static bool polled;
static uint8_t reply[HEADER+BATCH*WIDTH];

static void append(uint8_t kind, uint32_t tick, int32_t detail, uint8_t unit, uint8_t dp)
{
    history[next%CAPACITY]=(entry_t){next,tick,generation,detail,mode,kind,unit,dp};
    ++next;
    if (available<CAPACITY) ++available;
}

void meter_log_sync(void)
{
    taskENTER_CRITICAL();
    const uint32_t now=xTaskGetTickCount();
    uint8_t m=current_mode==MODE_MULTIMETER ? meter_submode : INACTIVE;
    bool scanning=meter_autoselect_is_running();
    if (scanning && m!=INACTIVE && mode!=INACTIVE) m=mode;
    bool busy=fpga_meter_transition_busy() || scanning || guard_active();
    /* Match fpga.c's USART2 acceptance rule. A queued command is not
     * evidence of a switched relay. Wait for wake and selector echo. */
    bool ready=m<8 && !busy && fpga.meter_soc_wake_ms!=0xffff &&
        fpga.meter_selector_confirmed && fpga.meter_mode_sequence_submode==m;
    uint8_t status=(ready?READY:0)|(busy?BUSY:0)|
        ((m==7 && meter_continuity_fast())?FAST:0)|
        ((m!=INACTIVE && meter_hold_is_on())?HELD:0);
    if (mode!=m) {
        ++generation;
        mode=m;
        flags=0;
        append(ML_SWITCHING,now,0,0,0);
    }
    if ((status^flags)&HELD) append(status&HELD?ML_HOLD:ML_RESUME,now,0,0,0);
    if ((status^flags)&READY)
        append(ready?ML_FUNCTION:(busy?ML_SWITCHING:ML_UNCONFIRMED),now,0,0,0);
    if (((status^flags)&FAST) && m==7) append(status&FAST?ML_FAST:ML_THRESHOLD,now,0,0,0);
    if (m==7 && ready && ((status^flags)&(READY|FAST))==0) status|=flags&CLOSED;
    flags=status;
    if (result==APPLYING) {
        /* A USB poll can interrupt the input task just before the setter. */
#ifdef CH1_STREAM
        guard_t g=guard_view();
        if (guard_remote_busy()) {
            if (g.request!=request || g.phase==GI_FAULT || g.phase==GI_RECOVER)
                result=FAILED;
            else requested_at=now;
        } else if (g.remote && g.request==request && g.phase==GI_IDLE && g.reason)
            result=FAILED;
        else
#endif
        if (now-requested_at>pdMS_TO_TICKS(7000)) result=FAILED;
        else if (generation!=expected) {
            if (mode!=target) result=FAILED;
            else if (ready) result=CONFIRMED;
        }
    }
    taskEXIT_CRITICAL();
}

void meter_log_publish(uint8_t kind, uint32_t tick, int32_t detail)
{
    taskENTER_CRITICAL();
    if (mode==meter_submode && (flags&READY)) append(kind,tick,detail,0,0);
    taskEXIT_CRITICAL();
}

void meter_log_contact(bool closed, uint32_t tick)
{
    taskENTER_CRITICAL();
    if (mode==7 && (flags&READY) && closed!=!!(flags&CLOSED)) {
        flags=(flags&~CLOSED)|(closed?CLOSED:0);
        append(closed?ML_CONTACT:ML_OPEN,tick,0,0,0);
    }
    taskEXIT_CRITICAL();
}

void meter_log_value(uint8_t m, uint32_t tick, float value, int digits, const char *unit)
{
    /* Decimal mantissa in the displayed unit, after resistance_in_ohms().
     * Keep repeated readings. The report tick, not LCD redraw, sets time. */
    const char *names[]={"V","mV","A","mA","Ohm","kOhm","MOhm","uA"};
    unsigned u=0;
    while (u<8 && strcmp(names[u],unit)) ++u;
    if (digits<0) digits=0;
    if (digits>6) digits=6;
    for (int i=0;i<digits;i++) value*=10;
    if (u==8 || !(value>-2147483520.f && value<2147483520.f)) {
        meter_log_publish(ML_INVALID,tick,0);
        return;
    }
    int32_t mantissa=(int32_t)(value+(value<0?-.5f:.5f));
    taskENTER_CRITICAL();
    if (mode==m && m==meter_submode && (flags&READY))
        append(ML_VALUE,tick,mantissa,u,digits);
    taskEXIT_CRITICAL();
}

bool meter_log_active(void)
{
    return polled && current_mode==MODE_MULTIMETER &&
           xTaskGetTickCount()-last_poll < pdMS_TO_TICKS(2000);
}

/* Only the normal input task applies requests. A local change, open
 * picker or timed-out command must not be replayed after reconnect. */
bool meter_log_input(bool blocked)
{
    meter_log_sync();
    taskENTER_CRITICAL();
    bool apply=false;
    uint8_t m=target;
    if (result==QUEUED) {
        if (blocked || mode>=8 || expected!=generation || (flags&BUSY) ||
            xTaskGetTickCount()-requested_at>pdMS_TO_TICKS(500)) result=REJECTED;
        else if (m==mode) result=(flags&READY)?CONFIRMED:FAILED;
        else { result=APPLYING; apply=true; }
    }
    taskEXIT_CRITICAL();
    if (apply) {
#ifdef CH1_STREAM
        if (!guard_request(m,request)) result=REJECTED;
#else
        meter_apply_function(m);
#endif
        meter_log_sync();
    }
    return apply;
}

/* Follow the same destinations as the mode picker. Source and remembered
 * function are compared twice so a local key wins during the USB handoff.
 * Only the input task may change the front end or request an FPGA restart. */
static struct {
    uint32_t tick;
    uint8_t source, function, destination;
    bool pending;
} route;

void instrument_command(const uint8_t *p, unsigned n)
{
    uint8_t state[3];
    taskENTER_CRITICAL();
    state[0]=current_mode;
    state[1]=meter_submode;
    state[2]=route.pending;
    bool valid=n==0 || (n==3 && !route.pending && p[0]==state[0] && p[1]==state[1] &&
        (p[2]==0 || p[2]==1 || p[2]==4) &&
        result!=QUEUED && result!=APPLYING);
    if (valid && n) {
        route.source=p[0];
        route.function=p[1];
        route.destination=p[2];
        route.tick=xTaskGetTickCount();
        state[2]=route.pending=true;
    }
    taskEXIT_CRITICAL();
    if (valid) esp_comm_send_response(0x98,state,sizeof state);
    else esp_comm_send_response(ESP_RSP_NAK,(uint8_t[]){ESP_ERR_NOT_READY},1);
}

int instrument_take(bool blocked)
{
    int dest=-1;
    taskENTER_CRITICAL();
    if (route.pending) {
        uint32_t elapsed=xTaskGetTickCount()-route.tick;
        if (blocked || route.source!=current_mode || route.function!=meter_submode ||
            elapsed>pdMS_TO_TICKS(500) || fpga_meter_transition_busy() ||
            meter_autoselect_is_running()) route.pending=false;
        /* Give CDC time to return the acknowledgement before the stream
         * takes ownership of the transmit endpoint. */
        else if (elapsed>=pdMS_TO_TICKS(30)) {
            dest=route.destination;
            route.pending=false;
        }
    }
    taskEXIT_CRITICAL();
    return dest;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void put32(uint8_t *p,uint32_t v)
{
    for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(i*8));
}

void meter_log_command(uint8_t cmd,const uint8_t *p,unsigned n)
{
    const unsigned size=cmd==0x2b?4:cmd==0x2c?8:13;
    if (n!=size || !get32(p) || (cmd==0x2d && (!get32(p+4) || p[12]>=8))) {
        esp_comm_send_response(ESP_RSP_NAK,(uint8_t[]){ESP_ERR_BAD_ARG},1);
        return;
    }
    meter_log_sync();
    uint32_t id=get32(p);
    taskENTER_CRITICAL();
    /* The first capabilities query assigns this volatile boot label. It
     * has no authority over hardware. A reboot clears it and both cursors. */
    if (!cookie && cmd==0x2b) cookie=id;
    bool bad=cmd!=0x2b && cookie!=id;
    if (!bad && cmd==0x2d) {
#ifdef CH1_STREAM
        if (p[12]>=2 && get32(p+4)!=request && !guard_client(get32(p+4))) bad=true;
#endif
        uint32_t r=get32(p+4);
        if (!bad && r==request && (target!=p[12] || expected!=get32(p+8))) bad=true;
        if (!bad && r!=request) {
            if (result==QUEUED || result==APPLYING || route.pending) bad=true;
            else {
                request=r;
                target=p[12];
                expected=get32(p+8);
                requested_at=xTaskGetTickCount();
                result=(mode<8 && generation==expected && !(flags&BUSY)) ? QUEUED:REJECTED;
            }
        }
    }
    uint32_t start=next, lost=0;
    if (!bad && cmd==0x2c) {
        last_poll=xTaskGetTickCount();
        polled=true;
        start=get32(p+4);
        if (next-start>available) {
            lost=next-start-available;
            start=next-available;
        }
    }
    unsigned count=next-start;
    if (count>BATCH) count=BATCH;
    reply[0]=1; reply[1]=mode; reply[2]=flags; reply[3]=result;
    put32(reply+4,cookie); put32(reply+8,generation); put32(reply+12,request);
    put32(reply+16,xTaskGetTickCount()); put32(reply+20,start);
    put32(reply+24,lost);
    reply[28]=count; reply[29]=0xff; reply[30]=target; reply[31]=portTICK_PERIOD_MS;
    for (unsigned i=0;i<count;i++) {
        const entry_t *e=&history[(start+i)%CAPACITY];
        uint8_t *v=reply+HEADER+WIDTH*i;
        put32(v,e->seq); put32(v+4,e->tick); put32(v+8,e->generation);
        put32(v+12,(uint32_t)e->detail);
        v[16]=e->mode; v[17]=e->kind; v[18]=e->unit; v[19]=e->decimals;
    }
    taskEXIT_CRITICAL();
    if (bad) esp_comm_send_response(ESP_RSP_NAK,(uint8_t[]){ESP_ERR_NOT_READY},1);
    else esp_comm_send_response(cmd+0x6a,reply,HEADER+WIDTH*count);
}
#endif
