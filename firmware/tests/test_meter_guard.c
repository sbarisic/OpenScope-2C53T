/* Exercise the same dispatch, frame acceptance and USB code as guest-stream.
 * No peripheral access or reference qualification in this harness. */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#define METER_GUARD_TEST
#define CH1_STREAM
#define DISPLAY_PIPELINE
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
#define portTICK_PERIOD_MS 1
#define xTaskGetTickCount() tick
enum { MODE_MULTIMETER=1, METER_RESULT_NORMAL=0, METER_RESULT_OVERLOAD,
       METER_RESULT_OVERRANGE, METER_RESULT_BLANK, FX_INTERLOCK, ESP_RSP_NAK, ESP_ERR_BAD_ARG,
       ESP_ERR_NOT_READY };
static uint32_t tick, meter_rx_dropped, warnings, writes, commits;
static uint8_t current_mode=MODE_MULTIMETER,meter_submode,response;
static bool busy,browsing;
static struct {
    uint16_t meter_mode_sequence_count,meter_soc_wake_ms;
    uint8_t meter_mode_sequence_submode,meter_selector_confirmed;
} fpga;
typedef struct {
    uint8_t submode,reject_reason,expected_frame_family,observed_frame_family,
            valid,is_hold,result_class;
    uint8_t dbg_nibbles[4];
    const char *unit_suffix;
    float value;
} meter_reading_t;
static meter_reading_t meter_reading;
static bool fpga_meter_transition_busy(void) {return busy;}
static bool meter_autoselect_is_running(void) {return false;}
static void audio_cue(int cue) {assert(cue==FX_INTERLOCK); ++warnings;}
static void esp_comm_send_response(uint8_t kind,uint8_t *data,unsigned len) {
    assert(data && len); response=kind;
}
#include "../src/drivers/meter_interlock.h"
static void fpga_request_meter_mode(uint8_t m)
{
    assert((!guard_enabled || m<2) && guard_allows(guard_epoch(),m));
    ++writes;
    ++fpga.meter_mode_sequence_count;
    fpga.meter_mode_sequence_submode=m;
    fpga.meter_selector_confirmed=1;
}
void guard_commit(uint8_t m) {assert(!guard_enabled || m<2);meter_submode=m;++commits;}
void meter_browse(void) {browsing=true;}
#include "../src/drivers/meter_guard.c"

static void report(float mv)
{
    uint8_t raw[12]={0x5a,0xa5};
    tick+=100;
    meter_reading.submode=fpga.meter_mode_sequence_submode;
    meter_reading.value=mv;
    meter_reading.unit_suffix="mV";
    meter_reading.valid=1;
    guard_rx(fpga.meter_mode_sequence_count,meter_reading.submode,raw,tick);
    guard_service();
}
static void low(void) {for (unsigned i=0;i<3;i++) report(1);}
static void recover(void) {
    guard_cancel(false);guard_service();report(0);
    assert(!guard_active() && meter_submode==0);
}
int main(void)
{
    assert(!guard_enabled);
    for (unsigned source=0;source<11;source++) for (unsigned target=0;target<11;target++)
        for (unsigned remote=0;remote<2;remote++) {
            meter_submode=source;
            last_usb=tick;
            assert(guard_request(target,remote));
            guard_service();
            if (gi_needs_ok(target)) {
                assert(state.phase==GI_CONFIRM && !guard_allows(state.epoch,target));
                guard_ok(state.epoch-1); assert(state.phase==GI_CONFIRM);
                guard_ok(state.epoch); guard_service();
            }
            report(0);
            assert(!guard_active() && meter_submode==target);
        }
    meter_submode=0;
    commits=writes=0;
    assert(guard_request(9,0));
    uint32_t stale=guard_epoch();
    guard_policy(true);
    guard_ok(stale);
    assert(state.phase==GI_RECOVER && !guard_allows(stale,9));
    guard_service();report(0);
    commits=writes=0;
    tick+=10;
    assert(guard_request(1,0));guard_service();
    assert(!guard_request(6,0));
    meter_reading.result_class=METER_RESULT_OVERLOAD;
    report(0);assert(!guard_active() && meter_submode==1 && commits==1);
    meter_reading.result_class=METER_RESULT_NORMAL;
    report(-115);
    assert(guard_request(6,0));guard_service();
    assert(state.phase==GI_BLOCK && writes==1 && warnings==1);
    low();assert(state.phase==GI_RETRY);
    guard_ok(state.epoch-1);assert(state.phase==GI_RETRY);
    guard_ok(state.epoch);guard_service();
    assert(state.phase==GI_AC);
    low();assert(state.phase==GI_DC && meter_submode==1);
    low();assert(state.reason==GR_UNTESTED);
    guard_cancel(true);guard_service();report(0);
    assert(browsing && !guard_active() && meter_submode==0);
    for (unsigned m=2;m<=10;m++) {
        assert(guard_request(m,0));guard_service();
        low();low();
        if (gi_needs_ok(m)) {
            assert(state.phase==GI_CONFIRM);guard_ok(state.epoch);guard_service();
            low();low();
        }
        assert(state.phase==GI_BLOCK && state.reason==GR_UNTESTED);
        assert(!guard_allows(state.epoch,m));
        recover();
    }
    assert(guard_request(6,0));guard_service();
    meter_reading.result_class=METER_RESULT_BLANK;
    uint32_t since=state.since;
    report(0);report(0);
    assert(state.phase==GI_AC && !state.lows && !state.valid && state.since==since);
    meter_reading.result_class=METER_RESULT_NORMAL;report(1);
    assert(state.phase==GI_AC && state.lows==1);
    meter_reading.result_class=METER_RESULT_BLANK;report(0);
    assert(state.phase==GI_BLOCK && state.reason==GR_INVALID);
    meter_reading.result_class=METER_RESULT_NORMAL;recover();
    for (unsigned fault=0;fault<6;fault++) {
        assert(guard_request(6,0));guard_service();
        meter_reading.result_class=METER_RESULT_BLANK;
        if (fault==0) meter_reading.dbg_nibbles[3]=3;
        if (fault==1) meter_reading.reject_reason=1;
        if (fault==2) meter_reading.is_hold=1;
        if (fault==3) ++meter_rx_dropped;
        if (fault==4) meter_reading.result_class=METER_RESULT_OVERLOAD;
        if (fault==5) fpga.meter_selector_confirmed=0;
        report(0);
        assert(state.phase==GI_BLOCK && state.reason==(fault==3?GR_LOSS:fault==4?GR_OVERLOAD:GR_INVALID));
        meter_reading=(meter_reading_t){0};recover();
    }
    assert(guard_request(7,0));guard_service();
    meter_rx_dropped++;report(0);
    assert(state.reason==GR_LOSS);recover();
    assert(guard_request(7,0));guard_service();
    meter_reading.is_hold=1;report(0);
    uint32_t w=warnings;
    report(0);assert(warnings==w && state.reason==GR_INVALID);
    meter_reading.is_hold=0;recover();
    uint8_t cmd[13]={1};
    guard_usb(cmd,5);assert(response==0x99 && get(reply+8)>0 && reply[25]==6);
    assert(!guard_client(77));
    put(cmd+5,77);guard_usb(cmd,9);
    assert(!guard_client(78));
    guard_usb(cmd,9);assert(guard_client(77) && !guard_client(77));
    guard_usb(cmd,9);tick+=501;assert(!guard_client(77));
    guard_usb(cmd,9);assert(guard_client(77));
    assert(guard_request(2,77));guard_service();
    put(cmd+5,77);put(cmd+9,state.epoch-1);
    guard_usb(cmd,13);assert(response==ESP_RSP_NAK && !cancelled);
    put(cmd+9,state.epoch);
    guard_usb(cmd,13);assert(response==0x99 && cancelled);
    guard_service();assert(state.phase==GI_RECOVER);report(0);
    assert(!guard_active());
    guard_usb(cmd,1);assert(guard_request(6,78));guard_service();
    tick+=2001;guard_service();assert(state.phase==GI_RECOVER);
    tick+=GI_STAGE_MS;guard_service();assert(state.phase==GI_FAULT);
    recover();
    assert(guard_request(2,0));guard_service();
    uint32_t epoch=state.epoch;
    guard_leave();guard_service();assert(!guard_allows(epoch,0));
#ifdef METER_ORDER_TEST
    for (unsigned ac=0;ac<2;++ac) {
        uint32_t id=100+ac;
        put(cmd+5,id);guard_usb(cmd,9);
        assert(guard_client(id) && guard_request(6,id));
        guard_service();
        assert(state.route==ac);
        if (!ac) low();
        assert(state.phase==GI_AC);
        meter_reading.result_class=METER_RESULT_BLANK;
        report(0);report(0);
        assert(!state.valid && state.lows==0 && initial_blanks==2);
        meter_reading.result_class=METER_RESULT_NORMAL;
        low();
        if (ac) low();
        assert(state.phase==GI_BLOCK && state.reason==GR_UNTESTED);
        guard_usb((uint8_t[]){1,0xab},2);
        assert(response==0x99);
        recover();
    }
#endif
    puts("PASS guard worker, inhibited routing, USB loss, cancel, events and recovery");
}
