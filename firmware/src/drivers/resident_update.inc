/* OpenScope-only. Run before starting acquisition, with raw CDC as the
 * sole transport. Never accept physical addresses or general flash writes. */
#include "usb_debug.h"
#include "flash_fs.h"
#include "watchdog.h"
#include "button_scan.h"
#include "fpga.h"
#include "stream.h"
#include <stdio.h>
static void rs_feed(void) {wdt_counter_reload();}
#include "resident_store.h"

static bool writable,testing;
static uint8_t work[512] __attribute__((aligned(4)));
static journal current,candidate;
static uint32_t latest;
bool rs_can_write(void) {return writable;}
static bool inventory(void)
{
    uint8_t m,t,c;
    if(flash_fs_raw_read_jedec(&m,&t,&c)!=FLASH_FS_OK || (m!=0xef && m!=0x5e) || t!=0x40 || c!=0x18)
        return false;
    current=candidate=(journal){0};
    latest=0;
    for(unsigned i=0;i<2;++i) {
        journal x;
        if(!scan_slot(i,&x)) return false;
        if(x.generation && latest==x.generation) return false;
        if(x.generation>latest) {latest=x.generation; candidate=x;}
        if(x.phase==GOOD_SET && x.generation>current.generation) current=x;
    }
    return true;
}
static void program(const journal *e,unsigned id)
{
    uint32_t crc;
    rs_header h;
    if(id>4 || e->slot>1 || !cached(e->slot,id,&h,&crc) ||
       crc!=e->digest[id]) return;
    rs_base=bases[id]; rs_limit=rs_base+capacities[id];
    rs_marker=header_at(id)+124;
    local_switch=true;
    install_screen();
    fwl_ram_install(cache_addr(e->slot,id),h.size);
}
#include "resident_stage.h"
static void send_line(const char *s)
{
    __set_BASEPRI(0);
    usb_debug_raw_write((const void*)s,strlen(s));
}
static int nibble(uint8_t c)
{
    if(c>='0' && c<='9') return c-'0';
    if(c>='a' && c<='f') return c-'a'+10;
    return -1;
}
static void packet(uint32_t *p,unsigned n)
{
    char line[160];
    if(n<20 || p[0]>9) goto invalid;
    uint32_t check;
    memcpy(&check,(uint8_t*)p+n-4,4);
    if(check!=~fwl_crc32_update(~0u,(const void*)p,n-4)) goto invalid;
    unsigned op=p[0],tx=p[1],role=p[2],arg=p[3];
    unsigned bytes=n-20;
    if(op==0 && !bytes) {
        snprintf(line,sizeof line,"RS2 2C53T %lu %lu %lu %lu %lu %lu %lu\r\n",
            (unsigned long)latest,(unsigned long)current.generation,(unsigned long)candidate.phase,
            (unsigned long)candidate.role,(unsigned long)candidate.reason,(unsigned long)candidate.tx,
            (unsigned long)candidate.attempt);
        send_line(line); return;
    }
    if(op==1 && role<5 && !bytes) {
        const rs_header *h=(const void*)(bases[role]+header_at(role));
        bool valid=rs_valid(role);
        snprintf(line,sizeof line,"ITEM %u %lu %lu %08lX %u %.24s\r\n",role,(unsigned long)capacities[role],
            (unsigned long)(valid?h->size:0),(unsigned long)(valid?h->crc:0),
            valid,valid?h->build:"invalid");
        send_line(line);return;
    }
    if(op==6 && !bytes) rs_reset(RS_NORMAL);
    if(op==8 && !bytes && !receiving && inventory() && candidate.tx==tx &&
       candidate.generation==arg && candidate.role==role) {
        if(role==PROVISION && candidate.phase==INSTALLING &&
           cache_intact(&candidate) && matches(&candidate,0)) {
            for(unsigned i=1;i<5;i++) if(!matches(&candidate,i)) {
                send_line("APPLY\r\n");program(&candidate,i);return;
            }
        } else if(role!=RS_SCOPE && update_role(role) && candidate.phase==RESTORING && current.generation &&
                  cache_intact(&current) && peers(&current,role)) {
            send_line("APPLY\r\n");program(&current,role);return;
        }
    }
    if(op==7 && !bytes && !receiving && inventory() && current.generation && cache_intact(&current) &&
       peers(&current,5)) {send_line("OK\r\n");return;}
    if(op==2 && !receiving && bytes==sizeof announced) {
        memcpy(announced,p+4,bytes);
        last_length=0;
        if(begin(tx,role,arg,announced)) {send_line("OK\r\n");return;}
    }
    if(op==3 && chunk(tx,role,arg,(const void*)(p+4),bytes)) {send_line("OK\r\n");return;}
    if(op==4 && !bytes && verify(tx)) {send_line("OK\r\n");return;}
    /* A lower MCU install requires its own opcode. No normal component
     * request with a default/zero role can replace this program. */
    if(((op==5 && role!=RS_SCOPE) || (op==9 && role==RS_SCOPE)) &&
       !bytes && apply(tx,arg,role)) {
        send_line("APPLY\r\n");
        if(role!=PROVISION) {program(&candidate,role); return;}
        rs_reset(RS_NORMAL);
    }
invalid:
    send_line("ERR\r\n");
}
static void maintenance(void)
{
    uint32_t packet_words[165];
    uint8_t input[64];
    unsigned used=0;
    int high=-1;
    bool bad=false;
    lcd_clear(0x0843);
    font_draw_string_center(160,84,"USB maintenance",0xffff,0x0843,&font_large);
    font_draw_string_center(160,132,"Keep power connected",0xfe60,0x0843,&font_medium);
    __set_BASEPRI(0); __enable_irq();
    usb_debug_raw_attach();
    for(;;) {
        rs_feed();
        __set_BASEPRI(0);
        unsigned n=usb_debug_raw_read(input);
        for(unsigned j=0;j<n;j++) {
            if(input[j]=='\n') {
                if(!bad && high<0 && used) packet(packet_words,used);
                else send_line("ERR\r\n");
                high=-1; used=0; bad=false;
            } else {
                int d=nibble(input[j]);
                if(d<0 || used>=sizeof packet_words) bad=true;
                else if(high<0) high=d;
                else {((uint8_t*)packet_words)[used++]=(high<<4)|d;high=-1;}
            }
        }
    }
}
static void recover_set(void)
{
    journal *j=&candidate;
    if(j->phase==INSTALLING || j->phase==TRIAL_SET || j->phase==RESTORING) {
        bool restoring=j->phase==RESTORING;
        if(j->role==RS_SCOPE && j->phase!=INSTALLING) maintenance();
        if(!matches(j,0) || (j->role!=PROVISION &&
            (!current.generation || !cache_intact(&current) || !peers(&current,j->role)))) maintenance();
        bool match=restoring?matches(&current,j->role):peers(j,5);
        switch(decide(j,match,boot==RS_PASSED,software)) {
        case WRITE_NEXT:
            if(!cache_intact(j)) break;
            for(unsigned id=1;id<5;id++) if(!matches(j,id)) {
                if(j->attempt>4 || j->attempt>=id) break;
                j->attempt=id;
                if(record_phase(j,INSTALLING)) program(j,id);
                break;
            }
            break;
        case TRY_ONCE:
            if(!cache_intact(j)) break;
            j->attempt=1;
            if(!record_phase(j,TRIAL_SET)) break;
            watchdog_init();
            if(j->role==RS_SDR || j->role==RS_RADIO) rs_reset(RS_TRIAL);
            testing=true;
            boot=j->role==RS_STREAMING ? RS_USB:RS_NORMAL;
            return;
        case ACCEPT:
            if(cache_intact(j) && record_phase(j,GOOD_SET)) rs_reset(RS_NORMAL);
            break;
        case REVERT:
            j->reason=j->phase==INSTALLING?1:2;
            if(!record_phase(j,RESTORING)) break;
            program(&current,j->role);
            break;
        case FINISH_REVERT:
            if(record_phase(j,REJECTED_SET)) rs_reset(RS_NORMAL);
            break;
        default: break;
        }
        maintenance();
    }
}
void rs_prepare(void)
{
    fwl_buf=work;
    writable=true;
    if(!inventory()) {writable=false;maintenance();}
    recover_set();
    if(boot==RS_SERVICE || !current.generation || !matches(&current,RS_SCOPE) ||
       !rs_valid(boot==RS_USB?RS_STREAMING:RS_INSTRUMENT)) maintenance();
    writable=false;
    fwl_buf=NULL;
}
bool rs_testing(void) {return testing;}
void rs_health(bool ready)
{
    if(!testing) return;
    if(ready && key_scans>30) rs_reset(RS_PASSED);
    if(xTaskGetTickCount()>1800) rs_reset(RS_NORMAL);
}
