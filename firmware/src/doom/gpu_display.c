#ifdef DOOM_GPU
#include "gpu.h"
#include <stddef.h>
#include "at32f403a_407.h"
#include "lcd.h"

/* Reuse the board's LCD DMA route (lcd.c, lcd_submit). AT32 XMC
 * increments the internal GRAM cursor on each write to the same DATA
 * halfword. Keep one RAMWR open across rows. The game has no LCD
 * shadow, DMA2 channel 1 has no other owner and audio uses TMR6. */
#define PANEL DMA2_CHANNEL1
// Exclusive lifetimes. No draw can still reference a flat at RAMWR.
static union { uint16_t lines[2][320]; uint32_t flat[1024]; } scratch;
static const uint8_t *copied;
const uint8_t *gpu_flat_copy(const uint8_t *src)
{
    if (((uintptr_t)src & 3) || (uintptr_t)src<0x08080000 ||
        (uintptr_t)src>0x080fe800) return src;
    if (copied==src) return (const uint8_t *)scratch.flat;
    copied=src;
    // The AT32's second bank is slow for random byte loads. Read
    // sequentially once per visible plane with aligned word accesses.
    const uint32_t *from=(const uint32_t *)src;
    for (unsigned i=0;i<1024;i+=4) {
        scratch.flat[i]=from[i];
        scratch.flat[i+1]=from[i+1];
        scratch.flat[i+2]=from[i+2];
        scratch.flat[i+3]=from[i+3];
    }
    return (const uint8_t *)scratch.flat;
}
static bool enabled;
static unsigned limit;
void gpu_lcd_init(void)
{
    crm_periph_clock_enable(CRM_DMA2_PERIPH_CLOCK,TRUE);
    enabled=!(PANEL->ctrl&1u);
    limit=0;
}

static bool drain(void)
{
    unsigned tries=50000;
    while (!(DMA2->sts&10) && --tries) {}
    unsigned status=DMA2->sts;
    PANEL->ctrl=0;
    DMA2->clr=15;
    __DSB();
    return tries && (status&10)==2;
}

bool gpu_present(const uint8_t *frame,const uint16_t *palette,unsigned rows)
{
    copied=NULL;
    if (!enabled || !rows || rows>240) return false;
    PANEL->paddr=(uintptr_t)LCD_DATA_ADDR;
    for (unsigned y=0;y<rows;y++) {
        // Original emits floor((i+1)*6/5)-floor(i*6/5) copies.
        const uint8_t *src=frame+320*((5*y+4)/6);
        uint16_t *dst=scratch.lines[y&1];
        for (unsigned x=0;x<320;x+=4) {
            dst[x]=palette[src[x]];
            dst[x+1]=palette[src[x+1]];
            dst[x+2]=palette[src[x+2]];
            dst[x+3]=palette[src[x+3]];
        }
        if (y && !drain()) goto fail;
        DMA2->clr=15;
        PANEL->maddr=(uintptr_t)dst;
        PANEL->dtcnt=320;
        __DSB();
        PANEL->ctrl=(1u<<14)|(1u<<10)|(1u<<8)|(1u<<7)|(1u<<4)|1u;
    }
    if (drain()) return true;
fail:
    enabled=false;
    limit++;
    lcd_set_window(0,0,320,rows);
    return false;
}
#endif
