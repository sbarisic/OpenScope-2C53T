#ifdef CH1_STREAM
#include "meter_interlock.h"
#ifndef METER_GUARD_TEST
#include "FreeRTOS.h"
#include "task.h"
#include "ui.h"
#include "fpga.h"
#include "meter_data.h"
#include "meter_autoselect.h"
#include "audio_service.h"
#include "esp_comm.h"
#endif
#include <string.h>
#include <math.h>

/* With the interlock enabled validation builds inhibit protected inputs.
 * Enabling this requires independent DC and AC reference measurements,
 * including special zero reports and cold/warm mux behavior. */
static const bool reference_verified = false;
/* A/B bench build only. A remote resistance request with an odd ID
 * checks AC first. Both orders retain the same hard routing inhibit. */
#ifdef METER_ORDER_TEST
static uint32_t initial_blanks;
#endif
bool guard_enabled, guard_config_fault;
guard_limits_t guard_limits={GI_DEFAULT,GI_DEFAULT};
static guard_t state;
static guard_sample_t live={.mode=GI_NONE};
static uint16_t live_seq;
static uint32_t dropped, last_usb, intent, intent_epoch;
static uint32_t issued,phase_seen;
static bool cancelled, completing, browse;
static uint32_t losses(void);
static uint16_t old_sequence;
static bool await_sequence;

static uint8_t prior;
static uint32_t now_ms(void) {return (uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS;}
enum { CAP=32, SIZE=20, COUNT=6 };
static uint8_t history[CAP][SIZE], reply[36+COUNT*SIZE];
static uint32_t next, available;
static void put(uint8_t *p,uint32_t v) {memcpy(p,&v,4);}
static uint32_t get(const uint8_t *p) {uint32_t v; memcpy(&v,p,4);return v;}

/* Serialize transitions, never the running sample stream. Readers can
 * distinguish missing events from missing measurement samples. */
static void event(uint32_t now)
{
    if (phase_seen==state.epoch) return;
    phase_seen=state.epoch;
    uint8_t *p=history[next%CAP];
    put(p,now);put(p+4,state.request);put(p+8,state.epoch);put(p+12,state.uv);
    p[16]=state.phase; p[17]=state.reason; p[18]=state.target;
    p[19]=state.valid ? state.measured : GI_NONE;
    next++;
    if (available<CAP) ++available;
}
guard_t guard_view(void)
{
    taskENTER_CRITICAL();
    guard_t v=state;
    taskEXIT_CRITICAL();
    return v;
}
bool guard_active(void) {return completing || state.phase!=GI_IDLE;}
/* The immediately preceding poll must name this exact request.
 * Called in the same critical section as meter_log_command's enqueue. */
bool guard_client(uint32_t request)
{
    bool match=intent && request==intent && intent_epoch==state.epoch &&
               now_ms()-last_usb<500;
    intent=0;
    return match;
}
uint32_t guard_epoch(void) {return state.epoch;}
bool guard_remote_busy(void) {return guard_active() && state.remote;}
bool guard_allows(uint32_t epoch,uint8_t mode)
{
    if (current_mode!=MODE_MULTIMETER || state.epoch!=epoch) return false;
    if (mode<2) return !guard_active() || state.route==mode;
    return (state.unchecked ? !guard_enabled && !guard_config_fault : guard_enabled && reference_verified) && losses()==dropped && gi_authorized(&state,epoch,mode,now_ms()) &&
           (!state.remote || (!cancelled && now_ms()-last_usb<2000));
}
static uint32_t losses(void)
{
#ifdef DISPLAY_PIPELINE
    return meter_rx_dropped;
#else
    return 0;
#endif
}
bool guard_request(uint8_t m,uint32_t usb_id)
{
    taskENTER_CRITICAL();
    if (current_mode!=MODE_MULTIMETER || guard_active() || m>=11 ||
        meter_autoselect_is_running() || fpga_meter_transition_busy()) {
        taskEXIT_CRITICAL();
        return false;
    }
    uint32_t now=now_ms();
    prior=meter_submode;
    cancelled=browse=false;
    dropped=losses();
    /* AC settles more slowly on the bench. Starting there leaves more
     * of the paired-evidence window for the worker after the DC check. */
    bool ac_first=true;
#ifdef METER_ORDER_TEST
    initial_blanks=0;
    if (m==6 && usb_id) ac_first=(usb_id&1)!=0;
#endif
    if (!guard_enabled && !guard_config_fault) gi_direct(&state,m,now);
    else gi_begin(&state,m,guard_limits,reference_verified,ac_first,now,
             live.mode==prior && live_seq==fpga.meter_mode_sequence_count ? &live : NULL);
    state.remote=usb_id!=0;
    state.request=usb_id;
    event(now);
    taskEXIT_CRITICAL();
    return true;
}
void guard_ok(uint32_t epoch)
{
    taskENTER_CRITICAL();
    uint32_t now=now_ms();
    if (epoch==state.epoch) gi_key(&state,true,now);
    event(now);
    taskEXIT_CRITICAL();
}
void guard_cancel(bool open_picker)
{
    taskENTER_CRITICAL();
    browse=open_picker;
    if (guard_active() && state.phase!=GI_RECOVER) {
        uint32_t now=now_ms();
        completing=false;
        gi_cancel(&state,GR_CANCEL,now);
        event(now);
    }
    taskEXIT_CRITICAL();
}
void guard_policy(bool enabled)
{
    taskENTER_CRITICAL();
    if (guard_active()) guard_cancel(false);
    intent=0;
    guard_enabled=enabled || guard_config_fault;
    if (state.phase==GI_IDLE) {
        state.reason=guard_enabled ? GR_ENABLED : GR_DISABLED;
        state.valid=false;
    }
    ++state.epoch;
    event(now_ms());
    taskEXIT_CRITICAL();
}
void guard_leave(void)
{
    taskENTER_CRITICAL();
    if (guard_active()) {
        state.phase=GI_IDLE;
        state.reason=GR_CANCEL;
        ++state.epoch;
        event(now_ms());
    } else ++state.epoch;
    phase_seen=state.epoch;
    completing=browse=await_sequence=false;
    live.mode=GI_NONE;
    taskEXIT_CRITICAL();
}

/* Called after the USART2 frame parser, not the UI snapshot. USART2
 * records selector sequence and time at frame completion. A display zero
 * with the special short signature (byte 7 bit 3) is not evidence of V. */
void guard_rx(uint16_t sequence,uint8_t mode,const volatile uint8_t *frame,uint32_t received)
{
    if (current_mode!=MODE_MULTIMETER || sequence!=fpga.meter_mode_sequence_count ||
        mode!=fpga.meter_mode_sequence_submode || fpga_meter_transition_busy()) return;
    const meter_reading_t *r=&meter_reading;
    guard_sample_t s={.tick=received*portTICK_PERIOD_MS,.mode=mode};
    if (frame[0]!=0x5a || frame[1]!=0xa5 ||
        !fpga.meter_selector_confirmed || fpga.meter_soc_wake_ms==0xffff ||
        r->submode!=mode || r->reject_reason || r->expected_frame_family!=r->observed_frame_family)
        s.reason=GR_INVALID;
    else if (r->result_class==METER_RESULT_OVERLOAD || r->result_class==METER_RESULT_OVERRANGE)
        s.reason=GR_OVERLOAD;
    else if (!r->valid || (mode<2 && (r->result_class!=METER_RESULT_NORMAL ||
             r->is_hold || (frame[7]&8) || !r->unit_suffix))) s.reason=GR_INVALID;
    else if (mode<2) {
        float scale=!strcmp(r->unit_suffix,"V") ? 1000000.0f :
                    !strcmp(r->unit_suffix,"mV") ? 1000.0f : 0;
        float v=r->value*scale;
        if (!scale || !(v>-2.0e9f && v<2.0e9f)) s.reason=GR_INVALID;
        else s.uv=(int32_t)(v+(v<0?-0.5f:0.5f));
    }
    /* The decoder also calls partial/mixed digits BLANK. Wait only for
     * the observed all-extinguished AC pattern, with framing intact. */
    bool blank=mode==1 && r->valid && r->result_class==METER_RESULT_BLANK &&
        frame[0]==0x5a && frame[1]==0xa5 && !r->reject_reason && !r->is_hold &&
        r->submode==mode && r->expected_frame_family==r->observed_frame_family &&
        !(frame[7]&8) && !r->dbg_nibbles[0] && !r->dbg_nibbles[1] &&
        !r->dbg_nibbles[2] && !r->dbg_nibbles[3];
    taskENTER_CRITICAL();
    uint32_t now=now_ms();
    if (current_mode==MODE_MULTIMETER && sequence==fpga.meter_mode_sequence_count &&
        !fpga_meter_transition_busy()) {
        live=s;
        live_seq=sequence;
        /* A later voltage report can still veto a queued protected
         * switch up to the point where the worker owns the front end. */
        if (!state.unchecked && state.phase==GI_APPLY && state.route>=2 && mode<2) {
            uint32_t cap=1000u*(mode ? state.limit.ac : state.limit.dc);
            if (losses()!=dropped || s.reason || now-s.tick>GI_SAMPLE_MS ||
                s.uv>=(int32_t)cap || s.uv<=-(int32_t)cap) {
                gi_cancel(&state,losses()!=dropped ? GR_LOSS : s.reason ? s.reason :
                          now-s.tick>GI_SAMPLE_MS ? GR_STALE : GR_HIGH,now);
                event(now);
            }
        }
        if (await_sequence && sequence!=old_sequence) await_sequence=false;
        if (!await_sequence && guard_active() && issued==state.epoch && state.route==mode &&
            (int32_t)(s.tick-state.since)>0) {
            if (losses()!=dropped) s.reason=GR_LOSS;
            if (state.phase==GI_APPLY || state.phase==GI_RECOVER) {
                /* A confirmed passive selector may validly report OL. */
                bool routed=fpga.meter_selector_confirmed && fpga.meter_soc_wake_ms!=0xffff;
                if (routed && now-s.tick<=GI_SAMPLE_MS &&
                    (mode<2 || ((!s.reason || s.reason==GR_OVERLOAD) &&
                     guard_allows(state.epoch,mode))))
                {
                    gi_applied(&state,true,now);
                    completing=true;
                }
            } else if (blank && fpga.meter_selector_confirmed &&
                       fpga.meter_soc_wake_ms!=0xffff && s.reason!=GR_LOSS &&
                       gi_wait_blank(&state,s.tick,now)) {
#ifdef METER_ORDER_TEST
                ++initial_blanks;
#endif
            } else gi_report(&state,s,now);
            event(now);
        }
    }
    taskEXIT_CRITICAL();
}

/* Only the input task dispatches the next operation. Issued is latched
 * before notifying the worker. Never wait for UART or LCD in a critical section. */
void guard_service(void)
{
    static uint32_t seen;
    static uint8_t routed=GI_NONE;
    static bool outstanding;
    uint8_t action=GI_NONE,commit=GI_NONE;
    bool warn=false;
    taskENTER_CRITICAL();
    uint32_t now=now_ms();
    if (current_mode!=MODE_MULTIMETER) {
        outstanding=false;
        routed=GI_NONE;
        seen=state.epoch;
        taskEXIT_CRITICAL();
        return;
    }
    if (state.phase!=GI_IDLE) {
        if (state.remote && (cancelled || now-last_usb>=2000) &&
            state.phase!=GI_RECOVER && state.phase!=GI_FAULT) gi_cancel(&state,GR_CANCEL,now);
        if (state.valid && now-state.last>GI_SAMPLE_MS && state.phase==GI_CONFIRM)
            state.valid=false;
        gi_tick(&state,now);
        event(now);
    }
    if (seen!=state.epoch) {
        seen=state.epoch;
        if (state.phase==GI_IDLE) {
            if (outstanding && completing) commit=state.route;
            routed=GI_NONE;
            outstanding=false;
        } else {
            if (!outstanding) routed=prior;
            outstanding=true;
            warn=state.phase==GI_BLOCK || state.phase==GI_FAULT;
            /* A new phase always invalidates earlier work. A monitored
             * voltage need not be reselected on each block/release edge. */
            if (state.phase!=GI_FAULT && (routed!=state.route ||
                state.phase==GI_RECOVER || state.phase==GI_APPLY ||
                state.phase==GI_DC || state.phase==GI_AC ||
                (state.phase==GI_BLOCK && state.reason==GR_TIMEOUT))) {
                old_sequence=fpga.meter_mode_sequence_count;
                await_sequence=true;
                action=routed=state.route;
            }
            issued=state.epoch;
            dropped=losses();
        }
    }
    taskEXIT_CRITICAL();
    if (action!=GI_NONE) fpga_request_meter_mode(action);
    if (commit!=GI_NONE) {
        guard_commit(commit);
        completing=false;
        if (browse) meter_browse();
        browse=false;
    }
    if (warn) audio_cue(FX_INTERLOCK);
}

/* Version 1: query [1], poll [1,cursor32,(optional) intent32], cancel [1,cursor32,id32,epoch32].
 * No USB opcode acknowledges a physical prompt. */
void guard_usb(const uint8_t *p,unsigned n)
{
#ifdef METER_ORDER_TEST
    if (n==2 && p[0]==1 && p[1]==0xab) {
        uint8_t stats[8];
        taskENTER_CRITICAL();
        put(stats,state.request);
        put(stats+4,initial_blanks);
        taskEXIT_CRITICAL();
        esp_comm_send_response(0x99,stats,sizeof stats);
        return;
    }
#endif
    if ((n!=1 && n!=5 && n!=9 && n!=13) || *p!=1 || (n==9 && !get(p+5))) {
        esp_comm_send_response(ESP_RSP_NAK,(uint8_t[]){ESP_ERR_BAD_ARG},1);return;
    }
    taskENTER_CRITICAL();
    if (n==13 && (completing || !guard_remote_busy() || get(p+5)!=state.request || get(p+9)!=state.epoch)) {
        taskEXIT_CRITICAL();
        esp_comm_send_response(ESP_RSP_NAK,(uint8_t[]){ESP_ERR_NOT_READY},1);return;
    }
    if (n==13) {
        cancelled=true;
        gi_cancel(&state,GR_CANCEL,now_ms());
        event(now_ms());
    }
    intent=n==9 && !guard_active() ? get(p+5) : 0;
    intent_epoch=state.epoch;
    last_usb=now_ms();
    uint32_t start=n==1 ? next : get(p+1);
    uint32_t lost=0;
    if (next-start>available) {lost=next-start-available; start=next-available;}
    unsigned count=next-start;
    if (count>COUNT) count=COUNT;
    reply[0]=2; reply[1]=state.phase; reply[2]=state.reason; reply[3]=state.target;
    put(reply+4,start);put(reply+8,lost);put(reply+12,state.epoch);
    put(reply+16,state.request);put(reply+20,state.uv);
    reply[24]=state.valid ? state.measured : GI_NONE;
    reply[25]=count; reply[26]=guard_limits.dc; reply[27]=guard_limits.ac;
    reply[28]=reference_verified | (guard_enabled<<1) | (guard_config_fault<<2);reply[29]=fpga.meter_mode_sequence_submode;
    reply[30]=meter_submode;reply[31]=state.remote;
    put(reply+32,state.last);
    for (unsigned i=0;i<count;i++) memcpy(reply+36+i*SIZE,history[(start+i)%CAP],SIZE);
    taskEXIT_CRITICAL();
    esp_comm_send_response(0x99,reply,36+count*SIZE);
}
#endif
