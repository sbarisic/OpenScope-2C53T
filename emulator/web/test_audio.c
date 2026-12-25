/* Deterministic service clock and fake timer outputs. */
#include "audio_record.h"
#include "buzzer_pwm.h"
#include "FreeRTOS.h"
#include <stdio.h>
#include <assert.h>

static unsigned now,hz,clips,first;
TickType_t xTaskGetTickCount(void) { return now; }
void buzzer_pwm_off(void) { hz=0; }
void buzzer_pwm_set(uint32_t f,uint32_t d) { assert(d<=50); hz=d?f:0; }
bool buzzer_playing(void) { return false; }
void buzzer_clip(unsigned f,unsigned to,unsigned ms,unsigned volume)
{
    assert(f && f<4000 && to<4000 && ms && volume<=10);
    hz=0;
    first=f;
    clips++;
}
static void tick(unsigned dt)
{
    now+=dt;
    audio_service(now,false,2700,40);
}
static void report(unsigned m,float x)
{
    audio_report(m,x,x,.0001f,now);
    tick(0);
}
static void storage(void)
{
    uint32_t page[512];
    memset(page,255,sizeof page);
    assert(audio_scan(page,512,NULL)==6);
    audio_record_t r={AUDIO_V1,audio_config,0};
    r.check=audio_checksum(&r);
    memcpy(page+6,&r,sizeof r);
    audio_config_t c={0};
    assert(audio_scan(page,512,&c)==6+AUDIO_WORDS && !memcmp(&c,&audio_config,sizeof c));
    page[500]=0;
    assert(!audio_scan(page,512,&c));
    page[500]=UINT32_MAX;
    page[6+AUDIO_WORDS]=AUDIO_V1;
    assert(!audio_scan(page,512,&c) && c.ui==5);
    page[6+AUDIO_WORDS]=UINT32_MAX;
    page[8]^=1;
    assert(!audio_scan(page,512,NULL));
    c.mode[2].span=7;
    assert(!audio_valid(&c));
    puts("PASS erased, valid, torn, corrupt, foreign and out-of-range settings");
}
int main(void)
{
    storage();
    audio_context(true,0,true,false,now);
    report(0,.005f); assert(!hz);
    report(0,-.005f); assert(!hz);
    report(0,3); unsigned f=hz; assert(f>800 && f<3200);
    report(0,-3); assert(hz==f && audio_status().negative);
    tick(125); assert(!hz);
    tick(125); assert(hz==f);
    audio_cue(FX_ACCEPT); tick(0); assert(!hz && clips==1);
    report(0,1); tick(71); tick(39); assert(hz && hz<f);
    audio_context(true,0,true,true,now); tick(0); assert(!hz);
    tick(100);
    audio_context(true,0,true,false,now);
    audio_report(0,3,3,.001f,now-1); tick(0); assert(!hz);
    report(0,5); assert(hz==3200);
    tick(751); assert(!hz && !audio_status().valid);
    audio_context(true,6,true,false,now);
    monitor_config_t *r=audio_mode(6);
    report(6,0); assert(hz==3200);
    report(6,100); f=hz;
    report(6,1000); assert(hz<f);
    for (unsigned i=1;i<=6;i++) {
        r->span=i;
        report(6,audio_span(6,i)); assert(hz==800);
    }
    r->span=2;
    unsigned n=clips;
    report(6,220); tick(200); report(6,220);
    assert(!hz && clips==n+1 && audio_status().above);
    r->span=3;
    report(6,220); assert(hz>800);
    audio_invalid(6,true); tick(0); assert(!hz && clips==n+1);
    audio_context(true,0,true,false,now);
    monitor_config_t *p=audio_mode(0);
    p->features=PEAK_ALERT;
    report(0,1); report(0,1.006f); assert(clips==n+1);
    report(0,1.011f); assert(clips==n+2 && !hz);
    tick(100); report(0,1.03f); tick(200); assert(clips==n+3);
    tick(100);
    now=UINT32_MAX-350;
    audio_reconfigure();
    p->features=HIGH_ALARM|LOW_ALARM;
    p->high=5; p->low=-1; p->repeat=1;
    report(0,5); assert(!audio_status().alarm);
    report(0,6); assert(first==2600 && audio_status().alarm==1);
    tick(120); tick(86); tick(300); report(0,4.99f);
    assert(audio_status().alarm==1);
    tick(494); assert(first==2600 && clips==n+6);
    report(0,4.96f); assert(!audio_status().alarm);
    report(0,-2); assert(first==1400 && audio_status().alarm==-1);
    audio_context(false,0,false,false,now);
    audio_preview(FX_START); tick(1);
    audio_usb(1500,100,30);
    audio_service(now,true,2700,40); assert(hz==2700);
    tick(2); assert(!hz);
    for (int i=0;i<FX_COUNT;i++) { audio_preview(i); tick(1); audio_cancel_preview(); assert(!hz); }
    /* Test the other repeat options, rearm and cancellation. */
    audio_context(true,1,true,false,now);
    monitor_config_t *ac=audio_mode(1);
    for (unsigned i=0;i<4;i++) {
        ac->span=i;
        report(1,audio_span(1,i));
        assert(hz==3200);
    }
    ac->features=HIGH_ALARM;
    ac->high=5;
    for (unsigned r=0;r<4;r++) {
        ac->repeat=r;
        report(1,1);
        unsigned start=clips;
        report(1,5.1f);
        assert(audio_status().alarm==1 && clips==start+1);
        for (int i=0;i<520;i++) {
            tick(10);
            if (!(i%20)) report(1,5.1f);
        }
        assert(clips-start==(r==0?2:r==1?12:r==2?4:30));
        audio_context(true,1,true,true,now);
        tick(1);
        assert(!audio_status().valid && !hz);
        audio_context(true,1,true,false,now);
    }
    audio_context(true,0,true,false,now);
    p->features=PITCH;
    n=clips;
    report(0,6); tick(120); report(0,5); tick(20); report(0,6);
    assert(clips==n+1);
    report(0,5); tick(180); report(0,5); report(0,6);
    assert(clips==n+2);
    audio_context(false,0,false,false,now);
    audio_config.ui=0;
    audio_preview(FX_CLICK); tick(5); assert(clips==n+2);
    audio_shutdown(false);
    audio_service(now,true,2700,40); assert(!hz);
    puts("PASS audio spans, HOLD, freshness, peaks, alarms, wrap, preview, priority and shutdown");
}
