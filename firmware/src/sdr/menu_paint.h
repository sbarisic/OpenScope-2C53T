#pragma once

/* A value outside 0..5 means the page has not been painted yet. */
static inline unsigned radio_menu_tiles(unsigned previous,unsigned selected)
{
    if(previous>=6 || selected>=6) return 0x3fu;
    return (1u<<previous) ^ (1u<<selected);
}
