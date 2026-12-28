/* Fixed manager. No application, LCD or service-table calls on the
 * recovery path. SPI2 and the polling CDC endpoint are the only owners. */
#ifndef RS3_TEST
#include "at32f403a_407.h"
#include "rs3_boot.h"
#include "rs3_validate.h"
#include "flash_fs.h"
#include "watchdog.h"
#include "usb_debug.h"
#include <stdio.h>
extern void system_clock_config(void);
#endif
extern const uint8_t *rs_unpack(void *,const uint8_t *,unsigned,unsigned);
static const uint8_t *rs_internal(unsigned id) {return (const void*)(uintptr_t)bases[id];}
#ifndef RS3_TEST
static void rs_feed(void) {wdt_counter_reload();}
#endif
#ifndef RS3_ARCADE
static uint32_t scratch3[17000];
static uint8_t packed3[52*1024];
static bool wire_ok(unsigned addr,const rs_header *h)
{
    if(h->first+h->second>sizeof packed3 ||
       fwl_w25q_read(addr,packed3,h->size-128) ||
       ((h->first+h->second)&1 && packed3[h->size-129])) return false;
    const uint8_t *p=rs_unpack(scratch3,packed3,h->first,65536);
    if(!p) return false;
    uint32_t crc=fwl_crc32_update(~0u,p,65536);
    rs_feed();
    p=rs_unpack(scratch3,packed3+h->first,h->second,RS_WIRE-65536);
    return p && ~fwl_crc32_update(crc,p,RS_WIRE-65536)==h->wire_crc;
}
#endif
#include "rs3_store.h"
#ifndef RS3_ARCADE
static unsigned legacy_slot;
static bool legacy_good(void)
{
    /* RS2 used 64-byte records. Never treat an unknown cache as free. */
    static const unsigned offsets[]={0,0x80000,0x9c800,0xb9000,0xdc000};
    static const unsigned limits[]={524288,116736,116736,143360,116736};
    uint32_t best[16]={0};
    for(unsigned s=0;s<2;s++) {
        uint32_t rec[16]={0};
        journal newer;
        if(!scan_slot(s,&newer)) return false;
        if(newer.generation) continue;
        for(unsigned c=0;c<2;c++) for(unsigned i=0;i<16;i++) {
            uint32_t x[16];
            if(fwl_w25q_read(fwl_slot_base(s)+4096*c+64*i,(void*)x,64)) return false;
            if(x[0]!=0x3252534f || x[15]!=0x32564b4f || x[2]!=s || !x[1] ||
               x[5]!=i+1 || x[14]!=~fwl_crc32_update(~0u,(void*)x,56)) continue;
            if(rec[5]==x[5] && memcmp(x,rec,64)) return false;
            if(x[5]>rec[5]) memcpy(rec,x,64);
        }
        if(!rec[5] || (rec[4]!=GOOD_SET && rec[4]!=STAGED_SET && rec[4]!=REJECTED_SET)) return false;
        if(rec[4]==GOOD_SET) {
            if(rec[1]==best[1]) return false;
            if(rec[1]>best[1]) memcpy(best,rec,64);
        }
    }
    if(!best[1]) return false;
    legacy_slot=best[2];
    for(unsigned i=0;i<5;i++) {
        uint32_t addr=fwl_slot_base(legacy_slot)+8192+offsets[i],crc=~0u;
        uint32_t h[32];
        if(fwl_w25q_read(addr+((i==0 || i==3)?512:0),(void*)h,128) ||
           h[0]!=0x3252534f || h[1]!=0x2c53 || h[2]!=2 || h[3]!=i ||
           h[5]!=0x08007000+offsets[i] || h[6]<128 || h[6]>limits[i] ||
           h[31]!=0x32564b4f || h[30]!=~fwl_crc32_update(~0u,(void*)h,120)) return false;
        for(unsigned j=0;j<h[6];j+=512) {
            unsigned n=h[6]-j;
            if(n>512) n=512;
            if(fwl_w25q_read(addr+j,fwl_buf,n)) return false;
            crc=fwl_crc32_update(crc,fwl_buf,n);
            rs_feed();
        }
        if(~crc!=best[8+i]) return false;
    }
    return true;
}
#else
/* Initial provisioning writes the first half of B. The trusted PC checks
 * the live CRCs against its backups before arming. No writes on boot.
 * Once the first GOOD is published, the ordinary RS3 peer checks take over. */
enum { legacy_slot=1 };
static bool arcade_armed;
static bool legacy_good(void) {return arcade_armed;}
static bool arcade_inventory(uint32_t *out)
{
    static const unsigned start[]={FWL_SLOT_A,FWL_SLOT_B,FWL_SLOT_B+2*ARC_SPAN};
    for(unsigned i=0;i<3;i++) {
        unsigned end=i?FWL_SLOT_B+FWL_SLOT_SPAN:FWL_SLOT_B;
        uint32_t crc=~0u;
        for(unsigned addr=start[i];addr<end;addr+=512) {
            if(fwl_w25q_read(addr,fwl_buf,512)) return false;
            crc=fwl_crc32_update(crc,fwl_buf,512);
            rs_feed();
        }
        out[i]=~crc;
    }
    out[3]=~fwl_crc32_update(~0u,(const void*)0x08080000,0x80000);
    return true;
}
#endif
#ifndef RS3_TEST
void rs_reset(unsigned request)
{
    __disable_irq();
    RS3_TOKEN[2]=~fwl_crc32_update(~0u,(const void *)RS3_STATE,sizeof *RS3_STATE) ^ request;
    RS3_TOKEN[1]=~(RS3_COOKIE+request);
    RS3_TOKEN[0]=RS3_COOKIE+request;
    __DSB();
    NVIC_SystemReset();
}
#endif
static unsigned boot;
static bool software;
static uint8_t work[512] __attribute__((aligned(4)));
static journal current,candidate;
static uint32_t latest;
bool rs_can_write(void) {return true;}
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
    if(id>=RS_COUNT || e->slot>1 || !cached(e->slot,id,&h,&crc) ||
       crc!=e->digest[id]) return;
    rs_base=bases[id]; rs_limit=rs_base+capacities[id];
    rs_marker=header_at(id)+124;
    local_switch=false;
    fwl_ram_install(cache_addr(e->slot,id),h.size);
}
#include "rs3_stage.h"
#ifndef RS3_TEST
static void send_line(const char *s)
{
    __set_BASEPRI(0);
    usb_debug_raw_write((const void*)s,strlen(s));
}
#endif
#if !defined(RS3_TEST) || defined(RS3_ARCADE)
static int nibble(uint8_t c)
{
    if(c>='0' && c<='9') return c-'0';
    if(c>='a' && c<='f') return c-'a'+10;
    return -1;
}
static void packet(uint32_t *p,unsigned n)
{
    char line[160];
    if(n<20 || p[0]<0x3300 || p[0]>0x3309) goto invalid;
    uint32_t check;
    memcpy(&check,(uint8_t*)p+n-4,4);
    if(check!=~fwl_crc32_update(~0u,(const void*)p,n-4)) goto invalid;
    unsigned op=p[0]-0x3300,tx=p[1],role=p[2],arg=p[3];
    unsigned bytes=n-20;
    if(op==0 && !bytes) {
#ifdef RS3_ARCADE
#define MANAGER_ID "ARC3"
#else
#define MANAGER_ID "RS3"
#endif
        snprintf(line,sizeof line,MANAGER_ID " 2C53T %lu %lu %lu %lu %lu %lu %lu\r\n",
            (unsigned long)latest,(unsigned long)current.generation,(unsigned long)candidate.phase,
            (unsigned long)candidate.role,(unsigned long)candidate.reason,(unsigned long)candidate.tx,
            (unsigned long)candidate.attempt);
        send_line(line); return;
    }
#ifdef RS3_ARCADE
    if((op==8 || op==9) && !receiving && !current.generation && !tx && !role && !arg) {
        uint32_t ids[4];
        arcade_armed=false;
        if(!arcade_inventory(ids)) goto invalid;
        if(op==8 && !bytes) {
            snprintf(line,sizeof line,"BACKUP %08lx %08lx %08lx %08lx\r\n",
                (unsigned long)ids[0],(unsigned long)ids[1],(unsigned long)ids[2],(unsigned long)ids[3]);
            send_line(line);return;
        }
        if(op==9 && bytes==sizeof ids && !memcmp(ids,p+4,sizeof ids)) {
            arcade_armed=true;
            send_line("OK\r\n");return;
        }
        goto invalid;
    }
#endif
    if(op==1 && role<RS_COUNT && !bytes) {
        const rs_header *h=(const void*)(uintptr_t)(bases[role]+header_at(role));
        bool valid=rs_valid(role);
        snprintf(line,sizeof line,"ITEM %u %lu %lu %08lX %u %.24s\r\n",role,(unsigned long)capacities[role],
            (unsigned long)(valid?h->size:0),(unsigned long)(valid?h->crc:0),
            valid,valid?h->build:"invalid");
        send_line(line);return;
    }
    if(op==6 && !bytes) rs_reset(RS_NORMAL);
    if(op==7 && !bytes && !receiving && inventory() && current.generation && cache_intact(&current) &&
       peers(&current,0)) {send_line("OK\r\n");return;}
    if(op==2 && !receiving && bytes==sizeof announced) {
        memcpy(announced,p+4,bytes);
        last_length=0;
        if(begin(tx,role,arg,announced)) {send_line("OK\r\n");return;}
    }
    if(op==3 && chunk(tx,role,arg,(const void*)(p+4),bytes)) {send_line("OK\r\n");return;}
    if(op==4 && !bytes && verify(tx)) {send_line("OK\r\n");return;}
    if(op==5 && !bytes && apply(tx,arg,role)) {
        send_line("APPLY\r\n");
#if defined(RS3_ARCADE) && !defined(RS3_TEST)
        usb_debug_manager_drain();
#endif
        rs_reset(RS_NORMAL);
    }
invalid:
    send_line("ERR\r\n");
}
#endif
#ifndef RS3_TEST
static void maintenance(void)
{
    uint32_t packet_words[264];
    uint8_t input[64];
    unsigned used=0;
    int high=-1;
    bool bad=false;
    usb_debug_init();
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
#endif
#include "rs3_trials.h"
static void recover_set(void)
{
    journal *j=&candidate;
    if(j->phase<INSTALLING || j->phase>RESTORING) return;
    if(j->phase!=RESTORING && !cache_intact(j)) {
        j->reason=3;
        if(!record_phase(j,RESTORING)) maintenance();
    }
    if(j->phase==INSTALLING) {
        for(unsigned id=0;id<RS_COUNT;id++) if(!matches(j,id)) {
            if(!(j->role&(1u<<id)) || (j->attempt&(1u<<id))) {
                j->reason=1;
                if(!record_phase(j,RESTORING)) maintenance();
                break;
            }
            j->attempt|=1u<<id;
            if(record_phase(j,INSTALLING)) program(j,id);
            maintenance();
        }
        if(j->phase==INSTALLING) {
            j->trials=trial_paths(j->role);
            boot=RS_NORMAL;
        }
    } else if(j->phase==TRIAL_SET) {
        if(!trial_ok(j,software && boot==RS_PASSED,RS3_STATE) || !peers(j,0)) {
            j->reason=2 | (j->trials<<8);
            if(!record_phase(j,RESTORING)) maintenance();
        } else j->trials&=j->trials-1;
    }
    if(j->phase==RESTORING) {
        if(!current.generation || !cache_intact(&current)) maintenance();
        for(unsigned id=0;id<RS_COUNT;id++) if(!matches(&current,id)) {
            unsigned flag=1u<<(id+8);
            if(!(j->role&(1u<<id)) || (j->attempt&flag)) maintenance();
            j->attempt|=flag;
            if(record_phase(j,RESTORING)) program(&current,id);
            maintenance();
        }
        if(record_phase(j,REJECTED_SET)) rs_reset(RS_NORMAL);
        maintenance();
    }
    if(!j->trials) {
        if(peers(j,0) && record_phase(j,GOOD_SET)) rs_reset(RS_NORMAL);
        maintenance();
    }
    if(!record_phase(j,TRIAL_SET)) maintenance();
    static const unsigned paths[]={RS_NORMAL,RS_USB,RS_TRIAL,RS_CAN};
    boot=paths[__builtin_ctz(j->trials)];
    RS3_STATE->trial=j->trials;
    RS3_STATE->generation=j->generation;
    RS3_STATE->challenge=trial_nonce(j);
    RS3_STATE->answer=0;
    watchdog_init();
}
#ifndef RS3_TEST
void rs3_start(unsigned cause,power_boot_t power)
{
    SCB->VTOR=0x08007000;
    __DSB(); __ISB();
    rs_feed();
    unsigned word=RS3_TOKEN[0], inverse=RS3_TOKEN[1];
    RS3_TOKEN[0]=RS3_TOKEN[1]=0;
    software=(cause&(POWER_RSTF_SW|POWER_RSTF_POR|POWER_RSTF_WDT|POWER_RSTF_WWDT|POWER_RSTF_LP))==POWER_RSTF_SW;
    if(software && word==~inverse && word-RS3_COOKIE<=RS_CAN_RETURN &&
       RS3_TOKEN[2]==(~fwl_crc32_update(~0u,(const void*)RS3_STATE,sizeof *RS3_STATE) ^ (word-RS3_COOKIE)))
        boot=word-RS3_COOKIE;
    else {
        memset((void*)RS3_STATE,0,sizeof(rs3_state));
        RS3_TOKEN[3]=0;
    }
    RS3_STATE->cause=cause;
    RS3_STATE->power=power;
    RS3_STATE->after=power_boot_after_poweroff();
    system_clock_config();
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK,TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK,TRUE);
    crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK,TRUE);
    CoreDebug->DEMCR|=CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL|=DWT_CTRL_CYCCNTENA_Msk;
    (void)flash_fs_init();
    fwl_buf=work;
    if(!inventory()) maintenance();
    recover_set();
    if(candidate.phase!=TRIAL_SET) {
        RS3_STATE->trial=0;
        RS3_STATE->generation=current.generation;
        if(boot==RS_SERVICE || !current.generation || !peers(&current,0)) maintenance();
        if(boot==RS_PASSED || boot==RS_TRIAL) boot=RS_NORMAL;
    }
    RS3_STATE->request=boot;
    RS3_STATE->origin=DWT->CYCCNT ^ (RS3_STATE->origin*1664525u+1013904223u);
    if(!RS3_STATE->origin) RS3_STATE->origin=1;
#ifdef RS3_ARCADE
    unsigned app=RS_SCOPE;
#else
    unsigned app=boot==RS_CAN?RS_CAN_APP:(boot==RS_RADIO_BOOT||boot==RS_TRIAL)?RS_RADIO:RS_SCOPE;
#endif
    const uint32_t *v=(const void*)bases[app];
    rs_feed();
    __disable_irq();
    SysTick->CTRL=0;
    SCB->ICSR=SCB_ICSR_PENDSTCLR_Msk|SCB_ICSR_PENDSVCLR_Msk;
    for(unsigned i=0;i<8;i++) NVIC->ICER[i]=NVIC->ICPR[i]=~0u;
    __set_BASEPRI(0);
    SCB->VTOR=bases[app];
    __DSB(); __ISB();
    __asm__ volatile("msr msp,%0\n cpsie i\n bx %1"::"r"(v[0]),"r"(v[1]):"memory");
    __builtin_unreachable();
}
#endif
