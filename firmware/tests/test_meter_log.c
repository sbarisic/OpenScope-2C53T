#define METER_LOG
#define METER_LOG_TEST
#include "meter_log.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
#define pdMS_TO_TICKS(x) (x)
#define portTICK_PERIOD_MS 1
#define MODE_MULTIMETER 1
#define ESP_RSP_NAK 0x82
#define ESP_ERR_BAD_ARG 1
#define ESP_ERR_NOT_READY 2
static struct { unsigned meter_soc_wake_ms,meter_selector_confirmed,meter_mode_sequence_submode; } fpga={1,1,0};
static unsigned current_mode=1,meter_submode,clock_ms=10,busy,held,calls;
static uint8_t packet[192],code;
static uint32_t xTaskGetTickCount(void) {return clock_ms;}
static bool fpga_meter_transition_busy(void) {return busy;}
static bool meter_autoselect_is_running(void) {return false;}
static bool meter_continuity_fast(void) {return true;}
static bool meter_hold_is_on(void) {return held;}
static void esp_comm_send_response(uint8_t c,const uint8_t *p,unsigned n)
{
    assert(n<=sizeof packet); memcpy(packet,p,n); code=c;
}
void meter_apply_function(uint8_t m)
{
    ++calls;
    meter_log_sync(); /* Poll pre-empts input before the local setter. */
    meter_submode=m; busy=1;
}
#include "../src/drivers/meter_log.c"

int main(void)
{
    uint8_t p[13]={42};
    meter_log_command(0x2b,p,3); assert(code==ESP_RSP_NAK);
    meter_log_command(0x2b,p,4);
    assert(code==0x95 && packet[2]==READY && packet[31]==1);
    put32(p+4,get32(packet+20));
    meter_log_value(0,11,-1.23f,2,"V");
    held=1; meter_log_sync();
    meter_log_value(0,12,-1.23f,2,"V");
    meter_log_command(0x2c,p,8);
    assert(code==0x96 && packet[28]==3 && (int32_t)get32(packet+44)==-123);
    assert(packet[69]==ML_HOLD && packet[89]==ML_VALUE && meter_log_active());
    put32(p+4,1); put32(p+8,generation); p[12]=7;
    meter_log_command(0x2d,p,13);
    assert(!meter_log_input(true) && result==REJECTED);
    put32(p+4,2); meter_log_command(0x2d,p,13);
    assert(meter_log_input(false) && result==APPLYING && calls==1);
    meter_log_command(0x2d,p,13);
    assert(!meter_log_input(false) && calls==1);
    p[12]=2; meter_log_command(0x2d,p,13);
    assert(code==ESP_RSP_NAK && calls==1); /* reused ID, different target */
    p[12]=7;
    busy=0; fpga.meter_mode_sequence_submode=7; meter_log_sync();
    assert(result==CONFIRMED && (flags&FAST));
    put32(p+4,3); meter_log_command(0x2d,p,13);
    assert(result==REJECTED); /* stale generation */
    put32(p+4,next);
    meter_log_contact(true,14); meter_log_contact(true,15);
    meter_log_publish(ML_BREAK,16,2); meter_log_contact(false,17);
    meter_log_command(0x2c,p,8);
    assert(packet[28]==3 && packet[49]==ML_CONTACT && packet[69]==ML_BREAK && packet[89]==ML_OPEN);
    for(unsigned i=0;i<70;i++) meter_log_value(7,i+20,50,0,"Ohm");
    meter_log_command(0x2c,p,8);
    assert(packet[28]==8 && get32(packet+24)==9);
    clock_ms+=2050; assert(!meter_log_active());
    current_mode=0; meter_log_sync();assert(mode==255 && !(flags&READY));
    instrument_command(NULL,0);
    assert(code==0x98 && packet[0]==0 && packet[1]==7 && !packet[2]);
    instrument_command((uint8_t[]){0,7,2},3);
    assert(code==ESP_RSP_NAK); /* never turn on the generator */
    instrument_command((uint8_t[]){0,7,1},3);
    assert(code==0x98 && packet[2] && instrument_take(false)==-1);
    clock_ms+=40;
    assert(instrument_take(false)==1 && instrument_take(false)==-1);
    instrument_command((uint8_t[]){0,7,4},3);
    clock_ms+=40;
    assert(instrument_take(true)==-1 && instrument_take(false)==-1);
    instrument_command((uint8_t[]){0,7,4},3);
    meter_submode=6;
    clock_ms+=40;
    assert(instrument_take(false)==-1);
    instrument_command((uint8_t[]){0,6,4},3);
    clock_ms+=40;
    assert(instrument_take(false)==4);
    puts("Meter log and instrument routing tests passed");
}
