#include "rs3_services.h"
#include "rs3_boot.h"
#include "button_scan.h"
#include "battery.h"
#include "rs3_control.h"
#include "rs3_system.h"
static uint32_t request_id;
static void rs_answer(const char *text)
{
    if(!request_id) {usb_debug_raw_write((const uint8_t*)text,strlen(text));return;}
    char reply[256];
    int n=snprintf(reply,sizeof reply,"!3%08lx%08lx%02x%.*s",(unsigned long)request_id,
        (unsigned long)RS3_STATE->origin,(unsigned)strcspn(text,"\r\n"),(int)strcspn(text,"\r\n"),text);
    if(n>0 && n<240) {
        snprintf(reply+n,sizeof reply-n,"%08lx\r\n",(unsigned long)rs_line_crc(reply,n));
        /* End with a short CDC packet even on a 64-byte boundary. */
        if((n+10)%64==0) {reply[n+9]='\r';reply[n+10]='\n';n++;}
        usb_debug_raw_write((const uint8_t*)reply,n+10);
    }
}
static int rs_command(const char *line)
{
    request_id=0;
    if(*line!='@') return rs_common(line);
    static uint32_t last;
    int op=rs_frame(line,RS3_STATE->origin,&request_id);
    if(op<0 || request_id==last) {
        rs_answer(op==-2?"STALE\r\n":op==-3?"UNSUPPORTED\r\n":"ERR frame\r\n");
        return -4;
    }
    last=request_id;
    return op;
}
static bool rs3_query(int command)
{
    if(command==-4) return true;
    static const unsigned ids[]={BTN_MENU,BTN_MENU,BTN_UP,BTN_DOWN,BTN_LEFT,BTN_RIGHT,BTN_OK};

#ifdef RS3_SCOPE
    const char *app="scope";
#elif defined(RS3_CAN)
    const char *app="can";
#else
    const char *app="radio";
#endif
    char line[208];
    if((command>=10 && command<=13) && sys_panel.open) {
        rs_answer("BUSY settings\r\n");return true;
    }
    if(rs_testing() && command>=2) {rs_answer("BUSY trial\r\n");return true;}
    if(command==0) {
        snprintf(line,sizeof line,"RS3 app=%s gen=%lu abi=1 caps=keys,battery,screen,settings,switch heap=%lu ticks=%lu session=%08lx appid=%.8s library=%.8s mode=%u\r\n",
            app,(unsigned long)RS3_STATE->generation,(unsigned long)xPortGetMinimumEverFreeHeapSize(),
            (unsigned long)xTaskGetTickCount(),(unsigned long)RS3_STATE->origin,
            ((const rs_header*)(SCB->VTOR+512))->build,((const rs_header*)RS_BASE_5)->build,
#ifdef RS3_SCOPE
            (unsigned)current_mode
#elif defined(RS3_CAN)
            (unsigned)cl_state
#else
            (unsigned)page
#endif
        );
    } else if(command==1) {
        battery_info_t b=battery_info();
        battery_runtime_t r=battery_runtime();
        snprintf(line,sizeof line,"RS3 mv=%u pct=%u usb=%u runtime=%u state=%u samples=%u history_s=%lu prior_min=%u valid=%u\r\n",
            b.mv,b.pct,b.usb,r.minutes,r.state,r.samples,(unsigned long)b.tick,r.last_minutes,!!b.mv);
    } else if((command>=2 && command<=8) || command==14) {
#ifdef RS3_SCOPE
        if(command==14) {
            if(current_mode!=MODE_SETTINGS || settings_depth || settings_edit_open()) {
                rs_answer("BUSY open Settings first\r\n"); return true;
            }
            settings_selected=SET_GLOBAL;
            command=8;
        }
#elif defined(RS3_RADIO)
        if(page==RETURN || (command==14 && page!=HOME)) {
            rs_answer("BUSY local confirmation\r\n"); return true;
        }
#endif
        unsigned key=command==14?BTN_SAVE:ids[command-2];
#ifdef RS3_CAN
        bool ok=cl_queue_key(key);
#else
        bool ok=button_scan_inject(key);
#endif
        strcpy(line,ok?"RS3 queued\r\n":"BUSY\r\n");
    } else {
        if(request_id) rs_answer("NATIVE\r\n");
        return false;
    }
    rs_answer(line);
    return true;
}
#ifdef RS3_CAN
static void rs3_can_command(const char *line)
{
    int op=rs_command(line);
    if(rs3_query(op)) return;
    if(!strncmp(line,"can ",4)) cmd_can(line+4);
    else if(!strncmp(line,"btn ",4)) route_btn(line+4,true);
    else if(op==10 || op==11 || op==13) {
        if(sys_panel.open || (cl_state!=CL_STOPPED && cl_state!=CL_FAULT)) {
            usb_send_str("BUSY stop CAN and close settings first\r\n");
            return;
        }
        extern volatile unsigned rs_can_target;
        taskENTER_CRITICAL();
        rs_can_target=op==11?RS_RADIO_BOOT:op==13?RS_SERVICE:RS_CAN_RETURN;
        bool queued=cl_queue_key(CL_KEY_EXIT);
        if(!queued) rs_can_target=RS_CAN_RETURN;
        taskEXIT_CRITICAL();
        usb_send_str(queued?"RS3 restarting\r\n":"BUSY\r\n");
    }
    else if(op==9 || !strncmp(line,"screen dumpbin",14)) {
        cl_display_hold=true;
        TickType_t start=xTaskGetTickCount();
        while(cl_display_busy && xTaskGetTickCount()-start<pdMS_TO_TICKS(500)) vTaskDelay(1);
        if(!cl_display_busy && cl_active()) cmd_screen_dumpbin(op==9?"":line+14);
        else usb_send_str("BUSY\r\n");
        cl_display_hold=false;
    } else usb_send_str("ERR unsupported\r\n");
}
void rs3_can_console(void *arg)
{
    usb_debug_raw_attach();
    uint8_t data[64];
    char line[80];
    unsigned used=0;
    bool bad=false;
    for(;;) {
        unsigned n=usb_debug_raw_read(data);
        for(unsigned j=0;j<n;j++) {
            if(data[j]=='\n' || data[j]=='\r') {
                line[used]=0;
                if(!bad && used) rs3_can_command(line);
                used=0;bad=false;
            } else if(data[j]<32 || data[j]>126 || used==sizeof line-1) bad=true;
            else line[used++]=data[j];
        }
        if(!usb_debug_connected()) {used=0; bad=false;}
        vTaskDelay(1);
    }
}
#endif
