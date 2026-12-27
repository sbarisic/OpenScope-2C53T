/* Included by usb_debug.c. This console runs in the shell task, never
 * the DMA ISR. Copy only scalar data or one row while the session is
 * pinned. The display and reader may release the pool during USB sends. */
#ifndef OPEN_CAN_CONSOLE_H
#define OPEN_CAN_CONSOLE_H

static void can_hex(const uint8_t *bytes, unsigned n)
{
    static const char hex[]="0123456789ABCDEF";
    char line[129];
    for (unsigned pos=0; pos<n;) {
        unsigned i=0;
        while (pos<n && i<128) {
            unsigned b=bytes[pos++];
            line[i++]=hex[b>>4];
            line[i++]=hex[b&15];
        }
        line[i]=0;
        usb_send_str(line);
    }
    usb_send_str("\r\n");
}

static void cmd_can(const char *args)
{
    if (!strcmp(args,"reset")) {
        usb_send_str(cl_queue_key(CL_KEY_RESET) ? "CAN resetting\r\n":"CAN unavailable\r\n");
        return;
    }
    if (!strcmp(args,"exit")) {
        usb_send_str(cl_queue_key(CL_KEY_EXIT) ? "CAN leaving\r\n":"CAN unavailable\r\n");
        return;
    }
    if (!strcmp(args,"bank")) {
        if (!cl_copy_bank(shell_bus_scratch)) { usb_send_str("CAN no bank\r\n"); return; }
#ifdef CAN_IMAGE
        /* Preserve the original packed bank interface for diagnostics. */
        uint8_t *p=shell_bus_scratch;
        if (p[6]&2) {
            _Static_assert(sizeof shell_bus_scratch>=1032,"CAN bank scratch");
            unsigned n=p[7]+((p[6]&4u)<<6),pos=0;
            memcpy(p+520,p+8,n);
            memset(p+8,0,512);
            for (unsigned i=0;i<n;i++) {
                unsigned v=p[520+i],end=pos+1+(v&127);
                if (end>4096) break;
                while (pos<end) {
                    if (v&128) p[8+pos/8]|=0x80u>>(pos%8);
                    pos++;
                }
            }
            if (pos!=4096) { usb_send_str("CAN bad bank\r\n"); return; }
            p[6]&=(1|CR_WAKE_BANK);
            p[7]=0;
        }
#endif
        usb_send_str("CAN bank ");
        can_hex(shell_bus_scratch,520);
        return;
    }
    bool live=!strncmp(args,"live ",5);
    bool history=!strncmp(args,"history ",8);
    unsigned index=0;
    if (live || history) {
        const char *p=args+(live ? 5:8);
        if (!*p) goto usage;
        while (*p) {
            if (*p<'0' || *p>'9') goto usage;
            index=index*10+(*p++-'0');
            if (index>=(live ? CM_LIVE:CM_HISTORY)) goto usage;
        }
    } else if (*args && strcmp(args,"status") && strcmp(args,"headers")) {
usage:
        usb_send_str("can status|live N|history N|bank|headers|reset|exit\r\n");
        return;
    }

    /* A stopped or faulted session retains its history. Never inspect a
     * session during its initialization or after its memory lease ends. */
    taskENTER_CRITICAL();
    unsigned state=cl_state, fault=cl_error;
    const cm_session *s=cl_session;
    if (!s || (state!=CL_RUN && state!=CL_STOPPED && state!=CL_FAULT)) {
        taskEXIT_CRITICAL();
        usb_debug_printf("CAN unavailable state=%u fault=%u\r\n",state,fault);
        return;
    }
    if (!strcmp(args,"headers")) {
        unsigned n=s->header_count*8u;
        memcpy(shell_bus_scratch,s->headers,n);
        taskEXIT_CRITICAL();
        usb_send_str("CAN headers ");
        can_hex(shell_bus_scratch,n);
        return;
    }
    if (live || history) {
        const cr_frame *p=history ? cm_back(s,index):
                          index<s->rows ? &s->live[index].frame:NULL;
        if (!p) {
            taskEXIT_CRITICAL();
            usb_send_str("CAN empty\r\n");
            return;
        }
        cr_frame f=*p;
        unsigned count=live ? s->live[index].count:1;
        taskEXIT_CRITICAL();
        cm_gm gm;
        if (cm_gm_id(&f,&gm))
            usb_debug_printf("GM pri=%u pid=%04X rsv=%02X src=%02X\r\n",
                             gm.priority,gm.pid,gm.reserved,gm.source);
        usb_debug_printf("CAN id=%lX flags=%u dlc=%u len=%u count=%u epoch=%u ticks=%08lX%08lX data=",
                         (unsigned long)f.id,f.flags,f.dlc,f.len,count,f.epoch,
                         (unsigned long)(f.ticks>>32),(unsigned long)f.ticks);
        can_hex(f.data,f.len);
        return;
    }
    cm_config c=s->config;
    unsigned wake_level=s->wake_level,wakes=s->rx.wakes;
    unsigned low=s->low, high=s->high, range=s->range, raw=s->raw;
    unsigned encoded=s->encoded, packed=s->packed, prime=s->primed_again;
    unsigned total=s->total, rows=s->rows, retained=s->retained, fd=s->fd;
    unsigned queue=s->high_water, spi=s->spi_cycles, decode=s->worst_cycles;
    unsigned discard=s->discarded, clipped=s->rx.clipped;
    unsigned rate=s->rx.rate, candidate=s->rx.candidate, tag=s->rx.previous_tag;
    unsigned missing=(unsigned)(s->rx.missed/4096);
    unsigned rejected=s->rejected, repaired=s->repaired, masked=s->masked_tag;
    uint32_t errors[CR_ERRORS];
    memcpy(errors,s->rx.errors,sizeof errors);
    taskEXIT_CRITICAL();

    usb_debug_printf("CAN state=%u fault=%u rate=%lu candidate=%lu total=%u fd=%u rows=%u retained=%u\r\n",
                     state,fault,(unsigned long)cr_baud[rate],(unsigned long)cr_baud[candidate],
                     total,fd,rows,retained);
    usb_debug_printf("input=%u invert=%u range=%u raw=%u low=%u high=%u manual=%u point=%u clip=%u\r\n",
                     c.source,c.invert,range,raw,low,high,c.rate,c.point,clipped);
    if (c.source==CM_SWCAN || wakes)
        usb_debug_printf("swcan=%u wake_level=%u wakes=%u\r\n",c.source==CM_SWCAN,wake_level,wakes);
    usb_debug_printf("crc=%lu stuff=%lu form=%lu gaps=%lu missing=%u discard=%u queue=%u spi=%u decode=%u tag=%u\r\n",
                     (unsigned long)errors[CR_CRC],(unsigned long)errors[CR_STUFF],
                     (unsigned long)errors[CR_FORM],(unsigned long)errors[CR_GAP],
                     missing,discard,queue,spi,decode,tag);
    usb_debug_printf("rejected=%u masked=%u repaired=%u encoded=%u packed=%u prime=%u\r\n",rejected,masked,repaired,encoded,packed,prime);
}
#endif
