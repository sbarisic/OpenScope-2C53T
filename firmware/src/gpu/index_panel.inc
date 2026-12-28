// While SPI receives row N, expand row N-1 and arm LCD DMA. The palette
// for N-1 is about to be reused, so do this before prepare_next().
#include "index_wire.h"
bool index_enabled;
unsigned index_short,index_packed,index_cycles;
static index_palette palettes[3];
static unsigned next_palette;
static bool next_tagged;
static struct {
    unsigned copies,slot,source;
    const index_palette *palette;
    bool draining;
} queued;

static uint16_t *index_input(unsigned slot)
{
    return slot?storage.gfx.ref:storage.gfx.actual;
}

static bool index_submit(void)
{
    if (!queued.copies) return true;
    uint16_t *line=storage.gfx.repeat[queued.slot];
    const uint16_t *input=index_input(queued.slot);
    if (queued.palette) {
        unsigned before=DWT->CYCCNT;
        index_expand(line,input,queued.palette);
        index_cycles+=DWT->CYCCNT-before;
    } else memcpy(line,input,640);
    scene *s=&storage.gfx.scene;
#ifdef GPU_RALLY
    if (run.path==ISLAND_FAST) city_pair(s,line,queued.source);
    else
#endif
    {
        if (s->composite) s->composite(s,line,queued.source);
        if (queued.copies==2) memcpy(line+320,line,640);
    }
    if (queued.draining && !panel_finish(PANEL)) return false;
    panel_start_dma(PANEL,line,320*queued.copies);
    queued.copies=0;
    queued.draining=true;
    return true;
}
