// One command at a time. Display owns all state changes and snapshots.
// The lower priority USB task can stall without blocking acquisition.
enum { EMPTY, REQUESTED, SAMPLING, READY };
static struct {
    volatile unsigned state;
    radio_op op;
    unsigned value,bytes,epoch,first,hz,rate;
    unsigned dial,quality,pi,volume,since;
    const char *error;
    uint8_t second[19200];
    char status[940];
} remote;

static void complete(const char *error)
{
    remote.error=error;
    __DMB();
    remote.state=READY;
}

static void capture_snapshot(const radio_block *b,unsigned gap)
{
    if(remote.state!=SAMPLING) return;
    if(generation!=remote.epoch || gap) {complete("discontinuity");return;}
    if(!remote.bytes) remote.first=b->tag&0x7fffff;
    memcpy(ram->snapshot+remote.bytes,b->data,sizeof b->data);
    remote.bytes+=sizeof b->data;
    if(remote.bytes==32*sizeof b->data) complete(NULL);
}

static void describe(uint32_t now)
{
    const als_status *s=page==CLOCK?&ram->clock.out:NULL;
    const als_status *d=s&&(s->verified||s->estimated)?s:&saved;
    unsigned age=(now-d->updated)/1000;
    char time[16],date[16];
    als_date t=clock_text(s,d,now,time,date);
    bool minute=time[3]!='-',hour=time[0]!='-',day=date[0]!='-';
    bool visible=minute||hour||day;
    if(!visible) age=0;
    char fm_info[160]="";
    if(page==CLOCK) {
        char stamp[48];
        hga_text(stamp,now);
        snprintf(fm_info,sizeof fm_info,"hga=[%s] hga_summer=%d bursts=%u accepted=%u parity=%u\r\n",
                 stamp,hungary.accepted?hungary.date.summer:-1,hungary.bursts,hungary.accepted,s->parity_errors);
    }
    if(page==FM) {
        fm_state *f=&ram->fm;
        snprintf(fm_info,sizeof fm_info,
            "dial=%u wide=%u pilot=%u mr=%u level=%u seek=%u pcm=%u rds=%u pi=%04X ps=[%s]\r\n",
            dial,radio_wide(),f->quality,f->mr,f->level,seek_left,audio_head,
            f->groups,f->pi,f->confirmed==15?f->ps:"");
    }
    snprintf(remote.status,sizeof remote.status,
        "OpenScope SDR v1\r\nBuild: " __DATE__ " " __TIME__ "\r\n"
        "online=%u center=%u epoch=%u blocks=%u gaps=%u drops=%u underruns=%u pixels=%lu\r\n"
        "keys=%lu view=%u carrier=%u aligned=%u frames=%u score=%u verified=%u kept=%u run=%u ranks=%u profiles=%u queue=%u slice_us=%u\r\n"
        "estimated=%u age=%u time=%s date=%s summer=%d offset_mHz=%d minute=%u hour=%u day=%u\r\n"
        "freq=%u span=%u range=%u clip=%u volume=%u filter=%u cursor=%u zoom=%u done=%u snap=%u usable=%u window=%u clip_n=%lu unstable=%u\r\n"
        "%scache:  A=%lu/%08lX B=%lu/%08lX\r\n",
        online,center,(unsigned)applied,produced,loss,dropped,starved,(unsigned long)lcd_stat_px,
        (unsigned long)key_scans,page,s?s->carrier:0,s?s->aligned:0,s?s->frames:0,
        s?(unsigned)s->quality:0,d->verified,
        s?als_stored(&ram->clock):0,s?ram->clock.run:0,s?ram->clock.ranked:0,s?ram->clock.profiles:0,peak_queue,peak_step/240,
        visible&&d->estimated,age,time,date,d->verified?t.summer:-1,s?(int)(s->offset*1000):0,
        minute?d->confidence[0]:0,hour?d->confidence[1]:0,day?d->confidence[2]:0,
        frequency,spans[span],range,clipped,volume,filter,cursor,zoom,done,snap,
        s?s->usable:0,s?s->window:0,(unsigned long)clip_count,s?s->unstable:0,
        fm_info,(unsigned long)fw_loader_slot_size(0),(unsigned long)fw_loader_slot_crc(0),
        (unsigned long)fw_loader_slot_size(1),(unsigned long)fw_loader_slot_crc(1));
}

static SDR_HOT void copy_audio(unsigned pos)
{
    // Bounded copy on the DSP task. Preserve little-endian wire order
    // without unaligned halfword stores or a slow-flash library call.
    for(unsigned i=0;i<FM_CHUNK;i++) {
        uint16_t x=ram->audio[(pos+i)&(FM_RING-1)];
        ram->snapshot[2*i]=x;
        ram->snapshot[2*i+1]=x>>8;
    }
}

static void service_remote(uint32_t now,uint16_t held_keys)
{
    static uint32_t started;
    if(remote.state==SAMPLING) {
        if(now-started>300 || generation!=remote.epoch) complete("interrupted");
        return;
    }
    if(remote.state!=REQUESTED) return;
    __DMB();
    unsigned n=remote.value;
    radio_op op=remote.op;
    if(shutdown.open && op!=R_STATUS && op!=R_SCREEN && op!=R_AUDIO) {
        complete("Power dialog open");
        return;
    }
    // Keep diagnostics and listening live. Never commit a stale local
    // selection over a tuning change from the PC.
#ifdef RS3
    if(sys_panel.open && op!=R_STATUS && op!=R_SCREEN) {complete("close System settings");return;}
#endif
    if((picker || pref_choice) && ((op>=R_HOME && op<=R_SEEK) || op==R_RETURN)) {
        complete("Close radio picker");
        return;
    }
    remote.bytes=remote.first=remote.rate=0;
    remote.epoch=generation;
    remote.hz=center;
    if(op==R_AUDIO) {
        // Pull one 50 ms packet. A short last USB transfer (5000 % 64)
        // flushes Windows CDC without the snapshot status workaround.
        // Leave the request pending while the DSP fills the producer ring.
        if(page!=FM || !online || !radio_wide()) {complete("FM only");return;}
        if(seek_left) {complete("seeking");return;}
        if(audio_head-audio_tail<FM_CHUNK) {
            if(xTaskGetTickCount()-remote.since>500) complete("audio timeout");
            return;
        }
        remote.epoch=audio_run;
        remote.first=audio_tail;
        remote.rate=FM_AUDIO;
        remote.dial=dial; remote.volume=volume;
        remote.quality=ram->fm.quality; remote.pi=ram->fm.pi;
        unsigned pos=audio_tail&(FM_RING-1);
        copy_audio(pos);
        audio_tail+=FM_CHUNK;
        remote.bytes=FM_CHUNK*2;
    } else if(op==R_SCREEN) {
        const uint8_t *p=lcd_shadow_bits();
        memcpy(ram->snapshot,p,19200);
        memcpy(remote.second,p+19200,19200);
        remote.bytes=38400;
    } else if(op!=R_STATUS) {
        if(page==RETURN||page==REFUSED) {complete("local confirmation");return;}
        if(!online && op!=R_HOME && op!=R_SETTINGS && op!=R_RETURN) {complete("offline");return;}
        if(held_keys) {complete("key active");return;}
        switch(op) {
#ifdef RESIDENT
        case R_RETURN:
            if(page!=HOME || !parked || (applied!=request && !failed) ||
               !rs_valid(RS_SCOPE) || !rs_valid(RS_INSTRUMENT)) {
                complete("idle home and resident scope required");return;
            }
            mute();
#ifdef RS3
            tile(6,7,n==RS_CAN?"Starting CAN...":n==RS_SERVICE?"USB maintenance...":"Starting OpenScope...",true);
#else
            tile(6,7,"Starting OpenScope...",true);
#endif
            describe(now);
            complete(NULL);
#ifdef RS3
            if(n==RS_CAN || n==RS_SERVICE) {
                vTaskDelay(pdMS_TO_TICKS(160));
                rs_reset(n);
            }
#endif
            (void)app_switch();
            view(REFUSED);
            return;
#endif
        case R_IQ:
            if(!center || page==SCAN || applied!=generation) {complete("tune first");return;}
            if(seek_left) {complete("seeking");return;}
            remote.rate=page==FM?FM_RATE:IQ_RATE;
            started=now;
            remote.state=SAMPLING;
            return;
        case R_PROFILE:
            if(page!=CLOCK || !als_profile(&ram->clock)) {complete("need idle clock decoder");return;}
            break;
        case R_HISTORY:
        case R_SYMBOLS: {
            if(page!=CLOCK) {complete("clock only");return;}
            als_clock *a=&ram->clock;
            /* Exclude the in-progress row. Unused rows are zeroed. */
            unsigned n=als_stored(a);
            uint32_t meta[]={trace_epoch,a->out.frames,n,now};
            uint8_t *p=ram->snapshot;
            memcpy(p,meta,sizeof meta);
            p+=sizeof meta;
            memset(p,0,(ALS_WINDOW-1)*sizeof a->soft[0]);
            for(unsigned j=0;j<n;j++)
                memcpy(p+j*sizeof a->soft[0],a->soft[(a->frame-n+j)%ALS_WINDOW],sizeof a->soft[0]);
            remote.bytes=sizeof meta+(ALS_WINDOW-1)*sizeof a->soft[0];
            if(op==R_HISTORY) {
                /* Append timestamps and segment IDs in the same row order.
                 * The original symbols layout remains a prefix. */
                p=ram->snapshot+remote.bytes;
                for(unsigned j=0;j<ALS_WINDOW-1;j++) {
                    unsigned k=(a->frame-n+j)%ALS_WINDOW;
                    uint32_t tag[]={j<n?a->boundary[k]:0,j<n?a->segment[k]:0};
                    memcpy(p,tag,sizeof tag);p+=sizeof tag;
                }
                remote.bytes=p-ram->snapshot;
            }
            remote.first=a->out.frames-n;
            remote.epoch=trace_epoch;
            break;
        }
        case R_TRACE: {
            if(page!=CLOCK || recent_count<400) { complete("need 1s clock");return; }
            /* Last second in sample order, plus the last completed symbol row.
             * No read cursor on device. Poll with overlap and deduplicate by seq. */
            als_clock *a=&ram->clock;
            als_status *s=&a->out;
            uint32_t meta[]={trace_epoch,sample_seq-400,now,s->frames,s->rejected,s->parity_errors,
                s->window,s->usable,s->unstable,s->drift,s->evidence[0],s->evidence[1],s->evidence[2]};
            float scores[]={s->peak,s->runner,s->margin[0],s->margin[1]};
            uint8_t *p=ram->snapshot;
            memcpy(p,meta,sizeof meta);p+=sizeof meta;
            memcpy(p,scores,sizeof scores);p+=sizeof scores;
            memcpy(p,a->soft[(a->frame+ALS_WINDOW-1)%ALS_WINDOW],240);p+=240;
            for(unsigned j=0;j<400;j++) {
                unsigned k=(recent_pos+1200+j)%1600;
                memcpy(p,&ram->recent[k],8);p[8]=ram->flags[k];p+=9;
            }
            remote.epoch=trace_epoch;remote.first=sample_seq-400;
            remote.bytes=p-ram->snapshot;remote.rate=400;
            break;
        }
        case R_BASEBAND: {
            if(page!=CLOCK || recent_count<1600) {complete("need 4s clock");return;}
            unsigned tail=1600-recent_pos;
            memcpy(ram->snapshot,ram->recent+recent_pos,tail*sizeof(als_iq));
            memcpy(ram->snapshot+tail*sizeof(als_iq),ram->recent,recent_pos*sizeof(als_iq));
            remote.bytes=sizeof ram->recent; remote.rate=400;
            break;
        }
        case R_BINS:
            if(page!=SPECTRUM) {complete("spectrum only");return;}
            memcpy(ram->snapshot,ram->plot.rows[(ram->plot.row+55)%56],320);
            remote.bytes=320; remote.rate=spans[span];
            break;
        case R_DIAL: case R_SEEK:
            if(page!=FM || !radio_wide()) {complete("FM only");return;}
            if(op==R_SEEK) seek_toggle();
            else {dial=n; seek_left=0; tune_fm();}
            break;
        case R_FM: case R_HOME: case R_SPECTRUM: case R_AM: case R_CLOCK: case R_SCAN: case R_SETTINGS: {
            if(op==R_FM && !radio_wide()) {complete("update SDR FPGA");return;}
            unsigned dest=op==R_FM?FM:op==R_HOME?HOME:op==R_CLOCK?CLOCK:op==R_SCAN?SCAN:
                          op==R_AM?AM:op==R_SETTINGS?SETTINGS:SPECTRUM;
            if(dest==CLOCK && page==CLOCK) break; /* keep the running session */
            from_scan=done=false;
            if(dest==SCAN){cursor=frequency;zoom=0;}
            for(unsigned i=0;i<7;i++) if(menu[i]==dest) selection=i;
            view(dest);
            break;
        }
        case R_TUNE:
            if(page!=SPECTRUM && page!=AM) {complete("spectrum or AM only");return;}
            frequency=n; view(page); break;
        case R_SPAN:
            if(page!=SPECTRUM) {complete("spectrum only");return;}
            span=n==50000?0:n==10000?1:2; view(page); break;
        case R_RANGE:
            if(n!=range) {range=n;done=false;view(page);}
            break;
        case R_VOLUME: volume=n; if(!volume) mute(); break;
        case R_FILTER: filter=n; break;
        case R_SNAP: snap=n; break;
        case R_CURSOR:
            if(page!=SCAN||n<scan_left||n>=scan_right) {complete("outside scan");return;}
            cursor=n; plot_dirty=true; break;
        case R_ZOOM:
            if(page!=SCAN) {complete("scan only");return;}
            zoom=n;done=false;view(SCAN);break;
        case R_PICK:
            if(page!=SCAN||!done) {complete("need completed scan");return;}
            action(BTN_OK,now);break;
        default: complete("unknown");return;
        }
        if(!remote.bytes) {
            if(page==SETTINGS && op>=R_HOME && op<=R_SEEK) {
                radio_list.title=NULL;
                pref_notice=SAVE_NONE;
            }
            last_draw=now-1000;
        }
    }
    if(!remote.bytes) describe(now);
    complete(NULL);
}
static SDR_HOT uint32_t checksum(uint32_t crc,const uint8_t *p,unsigned n)
{
    while(n--) {
        crc^=*p++;
        for(int i=0;i<8;i++) crc=(crc>>1)^(0xedb88320u & (0u-(crc&1)));
    }
    return crc;
}

#ifdef RS3
#include "rs3_console.inc"
#endif
static void reply(const char *line)
{
#ifdef RS3
    int op=rs_command(line);
    if(rs3_query(op)) return;
    if(op==9) line="sdr screen";
    if(op==10 || op==12 || op==13) line="sdr return confirm";
#endif
    remote.since=xTaskGetTickCount();
    remote.op=parse_request(line,&remote.value);
#ifdef RS3
    if(remote.op==R_RETURN) remote.value=op==12?RS_CAN:op==13?RS_SERVICE:RS_NORMAL;
#endif
    __DMB();
    remote.state=REQUESTED;
    while(remote.state!=READY) vTaskDelay(1);
    __DMB();
    char header[160];
    if(remote.error) {
        int n=snprintf(header,sizeof header,"ERR %s\r\n",remote.error);
        usb_debug_raw_write((uint8_t*)header,n);
    } else if(!remote.bytes) {
        // Windows CDC may wait indefinitely after an exact multiple of
        // 64 bytes. Insert a space before the final CRLF, preserving framing.
        unsigned len=strlen(remote.status);
        if(len && !(len%64)) {
            remote.status[len-2]=' ';
            remote.status[len-1]='\r';
            remote.status[len++]='\n';
        }
        usb_debug_raw_write((uint8_t*)remote.status,len);
    } else {
        unsigned n=remote.bytes, first=n>19200?19200:n;
        const uint8_t *table=(const uint8_t*)lcd_sdr_palette();
        bool screen=remote.op==R_SCREEN;
        uint32_t crc=screen?checksum(~0u,table,32):~0u;
        crc=checksum(crc,ram->snapshot,first);
        if(n>first) crc=checksum(crc,remote.second,n-first);
        int k=0;
        if(remote.op!=R_AUDIO) k=snprintf(header,sizeof header,"DATA %u %08lX epoch=%u hz=%u rate=%u first=%u\r\n",
                       n+(screen?32:0),(unsigned long)~crc,remote.epoch,remote.hz,
                       remote.rate,remote.first);
        if(remote.op==R_AUDIO) {
            k=snprintf(header,sizeof header,
                "DATA %u %08lX epoch=%u rate=%u first=%u dial=%u pilot=%u pi=%04X volume=%u\r\n",
                n,(unsigned long)~crc,remote.epoch,remote.rate,remote.first,
                remote.dial,remote.quality,remote.pi,remote.volume);
        }
        if(usb_debug_raw_write((uint8_t*)header,k) &&
           (!screen || usb_debug_raw_write(table,32)) &&
           usb_debug_raw_write(ram->snapshot,first) && n>first)
            usb_debug_raw_write(remote.second,n-first);
    }
    remote.state=EMPTY;
}
static void console(void *unused)
{
    usb_debug_raw_attach();
    char line[48];
    unsigned used=0;
    bool bad=false;
    uint8_t data[64];
    for(;;) {
        unsigned n=usb_debug_raw_read(data);
        for(unsigned j=0;j<n;j++) {
            if(data[j]=='\r'||data[j]=='\n') {
                line[used]=0;
                if(used||bad) reply(bad?"":line);
                used=0;bad=false;
            } else if(data[j]<32||data[j]>126||used==sizeof line-1) bad=true;
            else line[used++]=data[j];
        }
        vTaskDelay(4);
    }
}
