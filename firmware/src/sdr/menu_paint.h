#pragma once

/* A value outside 0..6 means the page has not been painted yet. */
static inline unsigned radio_menu_tiles(unsigned previous,unsigned selected)
{
    if(previous>=7 || selected>=7) return 0x7fu;
    return (1u<<previous) ^ (1u<<selected);
}
