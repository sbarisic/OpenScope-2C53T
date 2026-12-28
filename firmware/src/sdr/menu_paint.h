#pragma once

/* An index outside the tile array means the page has not been painted yet. */
static inline unsigned radio_menu_tiles(unsigned previous,unsigned selected,unsigned count)
{
    if(previous>=count || selected>=count) return (1u<<count)-1;
    return (1u<<previous) ^ (1u<<selected);
}
