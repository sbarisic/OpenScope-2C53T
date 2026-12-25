/* One task owns PB9. Other tasks publish events or new measurements.
 * The critical section also masks TMR6 (priority 7) during a handoff. */
#include "audio_service.h"
#include "buzzer_pwm.h"
#include "FreeRTOS.h"
#include "task.h"
#include <math.h>

audio_config_t audio_config = {
    .enabled=(1u<<FX_COUNT)-1, .ui=5, .alerts=5, .contact=8,
    .mode={{0,5,PITCH,1,0,2},{0,5,PITCH,1,0,2},{0,1000,PITCH,0,0,2}}
};
const char *const cue_names[FX_COUNT]={
    "Key click","Confirm","Back","Function","Hold","Release",
    "Startup","Shutdown","Low battery","Overload","Contact break",
    "Above span","High limit","Low limit","New peak","Continuity",
    "Positive V","Negative V","Lowest pitch","Highest pitch"
};
typedef struct { uint16_t start,end; uint8_t ms,parts; int16_t interval; } effect_t;
static const effect_t effects[]={
    {2200,1400,12,1,0},{1700,2000,38,2,700},{2400,2200,34,2,-700},
    {1100,2700,70,1,0},{2800,2800,60,1,0},{1400,1400,60,1,0},
    {900,1800,75,2,900},{2500,1000,130,1,0},{2900,2700,65,3,-700},
    {2400,2400,85,2,0},{3000,1200,45,2,0},{3200,900,110,1,0},
    {2600,3200,85,2,0},{1400,850,85,2,0},{1800,3100,39,1,0},
};
_Static_assert(sizeof effects / sizeof *effects == FX_CONTACT, "missing cue");
static audio_status_t state;
static bool meter, monitor, held, overload, seeded, closing, stopped;
static unsigned mode, output, output_duty, clips;
static uint32_t since, last, cooldown, alarm_due, recovered;
static float announced, quantum;
static bool span_pending, alarm_pending, peak_pending, warned;
static int event=-1, playing=-1;
static bool preview;
static uint32_t part_due, end, usb_end;
static unsigned part, usb_hz, usb_duty;
static bool busy;

float audio_span(unsigned m, unsigned i)
{
    static const float volts[]={2,5,12,24};
    static const float ohms[]={1e7f,10,100,1000,10000,100000,1000000};
    return m==6 ? ohms[i] : volts[i];
}
audio_status_t audio_status(void)
{
    taskENTER_CRITICAL();
    audio_status_t s=state;
    taskEXIT_CRITICAL();
    return s;
}
unsigned audio_output_hz(void) { return output; }
unsigned audio_clips(void) { return clips; }
static void silence(void)
{
    if (busy) buzzer_pwm_off();
    output=0;
    busy=false;
    playing=-1;
    preview=false;
}
static void tone(unsigned hz, unsigned duty)
{
    if (!duty || !hz) { silence(); return; }
    if (playing>=0) silence();
    if (output==hz && output_duty==duty) return;
    output_duty=duty;
    buzzer_pwm_set(hz,duty);
    output=hz;
    busy=true;
}
static unsigned volume(int id)
{
    return id==FX_CONTACT ? audio_config.contact :
           id<FX_BATTERY ? audio_config.ui : audio_config.alerts;
}
static bool enabled(int id)
{
    return volume(id) && (id==FX_INTERLOCK || (audio_config.enabled & (1u<<id)));
}
static bool measurement(int id) { return id>=FX_SPAN && id<=FX_PEAK; }
static void invalidate(void)
{
    state.valid=state.above=state.negative=false;
    state.hz=state.alarm=0;
    alarm_pending=peak_pending=span_pending=warned=false;
    if (!preview && (measurement(playing) || (playing==FX_OVERLOAD && held))) silence();
}
void audio_reset_peak(void)
{
    taskENTER_CRITICAL();
    state.peak=announced=0;
    seeded=peak_pending=false;
    taskEXIT_CRITICAL();
}
void audio_reconfigure(void)
{
    taskENTER_CRITICAL();
    invalidate();
    since=xTaskGetTickCount();
    taskEXIT_CRITICAL();
}
void audio_context(bool in_meter, unsigned m, bool active, bool hold, uint32_t now)
{
    active &= in_meter && audio_supported(m);
    taskENTER_CRITICAL();
    bool change=m!=mode || meter!=in_meter || active!=monitor;
    if (change || held!=hold) {
        mode=m; meter=in_meter; monitor=active; held=hold;
        since=now;
        invalidate();
        if (change) {
            state.breaks=0;
            state.peak=announced=0;
            seeded=overload=false;
        }
        if (event==FX_BREAK || event==FX_OVERLOAD) event=-1;
        if (playing==FX_BREAK || playing==FX_OVERLOAD || preview) silence();
    }
    taskEXIT_CRITICAL();
}

void audio_cue(cue_t id)
{
    taskENTER_CRITICAL();
    if ((id<FX_CONTACT || id==FX_INTERLOCK) && !closing && enabled(id) &&
        (event<FX_BATTERY || id>=FX_BATTERY)) event=id;
    taskEXIT_CRITICAL();
}
void audio_break(void)
{
    taskENTER_CRITICAL();
    ++state.breaks;
    audio_cue(FX_BREAK);
    taskEXIT_CRITICAL();
}
void audio_invalid(unsigned m, bool ol)
{
    taskENTER_CRITICAL();
    if (meter && mode==m && !held) {
        invalidate();
        if (ol && !overload && m!=6 && m!=7) audio_cue(FX_OVERLOAD);
        overload=ol;
    }
    taskEXIT_CRITICAL();
}
static void limits(monitor_config_t p,float x,float count)
{
    float lo=fmaxf(count,fabsf(p.low)*.005f), hi=fmaxf(count,fabsf(p.high)*.005f);
    if ((p.features & 6)==6) {
        float cap=(p.high-p.low)*.45f;
        lo=fminf(lo,cap); hi=fminf(hi,cap);
    }
    int a=0;
    if ((p.features&LOW_ALARM) && x<p.low+(state.alarm<0?lo:0)) a=-1;
    if ((p.features&HIGH_ALARM) && x>p.high-(state.alarm>0?hi:0)) a=1;
    if (a!=state.alarm) {
        state.alarm=a;
        state.trip=x;
        alarm_pending=a!=0;
        if (!preview && (playing==FX_LOW || playing==FX_HIGH)) silence();
    }
}
void audio_report(unsigned m,float raw,float filtered,float count,uint32_t received)
{
    if (!isfinite(raw) || !isfinite(filtered) || (m==6 && (raw<0 || filtered<0))) {
        audio_invalid(m,false);
        return;
    }
    if (!audio_supported(m) || !monitor) {
        taskENTER_CRITICAL();
        if (mode==m) overload=false;
        taskEXIT_CRITICAL();
        return;
    }
    taskENTER_CRITICAL();
    monitor_config_t p=*audio_mode(m);
    taskEXIT_CRITICAL();
    float x=fabsf(filtered), span=audio_span(m,p.span);
    unsigned hz=0;
    bool above=(p.features&PITCH) && x>span;
    if ((p.features&PITCH) && !above && (m==6 || x>.005f)) {
        float u=m!=6 ? (x-.005f)/(span-.005f) :
            p.span ? 1-x/span : 1-log10f(fmaxf(x,1))/7;
        hz=(unsigned)(800*exp2f(2*u)+.5f);
    }
    taskENTER_CRITICAL();
    if (meter && mode==m && !held && (int32_t)(received-since)>=0) {
        overload=false;
        if (monitor && xTaskGetTickCount()-received<=750) {
            if (m==1) raw=fabsf(raw);
            last=received;
            state.valid=true;
            state.negative=m==0 && filtered<-.005f;
            state.hz=hz;
            if (above && !warned) span_pending=warned=true;
            if (!above) {
                if (state.above) recovered=received;
                if (received-recovered>=150) warned=false;
                span_pending=false;
            }
            state.above=above;
            limits(p,raw,count);
            x=fabsf(raw);
            if (!seeded) {
                seeded=true;
                announced=state.peak=x;
                cooldown=received;
            } else if (x>state.peak) {
                state.peak=x;
                quantum=count;
                if (p.features&PEAK_ALERT) peak_pending=true;
            }
        }
    }
    taskEXIT_CRITICAL();
}
static void start_part(uint32_t now)
{
    effect_t c=playing==FX_INTERLOCK ? (effect_t){3100,1800,90,3,-400} : effects[playing];
    int delta=(int)part*c.interval;
    buzzer_clip(c.start+delta,c.end+delta,c.ms,volume(playing));
    ++part;
    ++clips;
    end=now+c.ms;
    part_due=end+32;
}
static void start(int id, bool test, uint32_t now)
{
    silence();
    if (!volume(id)) return;
    playing=id; preview=test; part=0; busy=true;
    if (id<FX_CONTACT || id==FX_INTERLOCK) start_part(now);
    else end=now+650;
}
void audio_cancel_preview(void)
{
    taskENTER_CRITICAL();
    if (preview) silence();
    taskEXIT_CRITICAL();
}
void audio_preview(int id)
{
    taskENTER_CRITICAL();
    if (preview) silence();
    event=-1;
    if (id>=0 && id<FX_COUNT && !closing && !meter) start(id,true,xTaskGetTickCount());
    taskEXIT_CRITICAL();
}
void audio_usb(uint32_t hz,uint32_t ms,uint32_t duty)
{
    taskENTER_CRITICAL();
    usb_hz=hz;
    usb_duty=duty;
    usb_end=xTaskGetTickCount()+ms;
    taskEXIT_CRITICAL();
}
void audio_shutdown(bool goodbye)
{
    taskENTER_CRITICAL();
    silence();
    event=-1;
    usb_hz=0;
    closing=true;
    stopped=!goodbye || !enabled(FX_STOP);
    if (!stopped) start(FX_STOP,false,xTaskGetTickCount());
    taskEXIT_CRITICAL();
}
static bool advance(uint32_t now)
{
    if (playing<0) return false;
    if (playing>=FX_CONTACT && playing!=FX_INTERLOCK) {
        if ((int32_t)(now-end)<0) {
            unsigned hz=playing==FX_CONTACT?2700:playing==FX_FLOOR?800:playing==FX_TOP?3200:2000;
            if (playing==FX_NEG && ((end-now)%250)<125) hz=0;
            if (hz!=output) buzzer_pwm_set(hz,4*volume(playing));
            output=hz;
            return true;
        }
    } else {
        if (buzzer_playing() || (int32_t)(now-end)<0) return true;
        if (part<(playing==FX_INTERLOCK ? 3 : effects[playing].parts)) {
            if ((int32_t)(now-part_due)>=0) start_part(now);
            return true;
        }
    }
    silence();
    return false;
}
static void service(uint32_t now,bool contact,unsigned hz,unsigned duty)
{
    if (closing) {
        if (!stopped && !advance(now)) stopped=true;
        return;
    }
    if (state.valid && now-last>750) invalidate();
    if (contact) {
        usb_hz=0;
        if (event!=FX_BREAK) event=-1;
        tone(hz,duty*audio_config.contact/8);
        return;
    }
    if (advance(now)) return;
    if (monitor && state.valid && state.alarm) {
        unsigned r=audio_mode(mode)->repeat;
        static const uint16_t interval[]={0,1000,5000,350};
        if (alarm_pending || (r && (int32_t)(now-alarm_due)>=0)) {
            alarm_pending=false;
            alarm_due=now+interval[r];
            if (audio_config.alerts) {
                start(state.alarm>0?FX_HIGH:FX_LOW,false,now);
                return;
            }
        }
    }
    if (event>=0) {
        int id=event;
        event=-1;
        if (enabled(id)) { start(id,false,now); return; }
    }
    if (usb_hz && (int32_t)(now-usb_end)<0) { tone(usb_hz,usb_duty); return; }
    usb_hz=0;
    if (!monitor || !state.valid || !audio_config.alerts ||
        (state.alarm && audio_mode(mode)->repeat==3)) { silence(); return; }
    if (span_pending) {
        span_pending=false;
        start(FX_SPAN,false,now);
        return;
    }
    if (peak_pending && (int32_t)(now-cooldown)>=0) {
        static const float frac[]={.001f,.005f,.01f,.05f,.1f};
        float delta=fmaxf(quantum,announced*frac[audio_mode(mode)->sensitivity]);
        peak_pending=false;
        if (state.peak>=announced+delta) {
            announced=state.peak;
            cooldown=now+300;
            start(FX_PEAK,false,now);
            return;
        }
    }
    tone(state.negative && now%250>=125 ? 0 : state.hz,4*audio_config.alerts);
}
void audio_service(uint32_t now,bool contact,unsigned hz,unsigned duty)
{
    taskENTER_CRITICAL();
    service(now,contact,hz,duty);
    taskEXIT_CRITICAL();
}
