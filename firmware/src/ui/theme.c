/*
 * FNIRSI 2C53T Color Theme System
 *
 * 4 built-in themes optimized for different viewing conditions.
 * Colors are RGB565 for direct ST7789V LCD use.
 */

#include "theme.h"

static theme_id_t current_theme_id;

static const theme_t themes[THEME_COUNT] = {
    /* THEME_DARK_BLUE — original FNIRSI default */
    {
        .background      = 0x0000, /* black */
        .grid            = 0x39E7, /* mid gray (raised for readability) */
        .grid_center     = 0x5AEB, /* lighter gray */
        .ch1             = 0xFFE0, /* yellow */
        .ch2             = 0x07FF, /* cyan */
        .trigger         = 0x07E0, /* green */
        .text_primary    = 0xFFFF, /* white */
        .text_secondary  = 0x8410, /* gray */
        .status_bar_bg   = 0x2104, /* dark gray */
        .menu_selected_bg = 0x2945,/* selected blue-gray */
        .highlight       = 0xFCA0, /* orange */
        .warning         = 0xF800, /* red */
        .success         = 0x07E0, /* green */
        .name            = "Dark Blue",
    },
    /* THEME_CLASSIC_GREEN — Tektronix-style */
    {
        .background      = 0x0000, /* black */
        .grid            = 0x0480, /* dark green (raised for readability) */
        .grid_center     = 0x06C0, /* medium green */
        .ch1             = 0x07E0, /* bright green */
        .ch2             = 0x07FF, /* cyan */
        .trigger         = 0xFFE0, /* yellow */
        .text_primary    = 0x07E0, /* green */
        .text_secondary  = 0x05a0, /* muted green */
        .status_bar_bg   = 0x0200, /* very dark green */
        .menu_selected_bg = 0x0320,/* dark green */
        .highlight       = 0xFFE0, /* yellow */
        .warning         = 0xF800, /* red */
        .success         = 0x07E0, /* green */
        .name            = "Classic Green",
    },
    /* THEME_HIGH_CONTRAST — white background */
    {
        .background      = 0xFFFF, /* white */
        .grid            = 0xC618, /* light gray */
        .grid_center     = 0x8410, /* medium gray */
        .ch1             = 0x001F, /* blue */
        .ch2             = 0xF800, /* red */
        .trigger         = 0x07E0, /* green */
        .text_primary    = 0x0000, /* black */
        .text_secondary  = 0x4a49, /* dark gray */
        .status_bar_bg   = 0xE71C, /* light gray */
        .menu_selected_bg = 0xC618,/* lighter gray */
        .highlight       = 0x001F, /* blue */
        .warning         = 0xb000, /* dark red */
        .success         = 0x0320, /* dark green */
        .name            = "High Contrast",
    },
    /* THEME_NIGHT_RED — dark environment */
    {
        .background      = 0x0000, /* black */
        .grid            = 0x5800, /* dark red (raised for readability) */
        .grid_center     = 0x7800, /* medium dark red */
        .ch1             = 0xF800, /* red */
        .ch2             = 0xFBE0, /* orange */
        .trigger         = 0xF800, /* red */
        .text_primary    = 0xF800, /* red */
        .text_secondary  = 0xd186, /* muted red */
        .status_bar_bg   = 0x2000, /* very dark red */
        .menu_selected_bg = 0x3000,/* dark red */
        .highlight       = 0xFBE0, /* orange */
        .warning         = 0xFFE0, /* yellow (stands out on red theme) */
        .success         = 0xFBE0, /* orange */
        .name            = "Night Red",
    },
};

void theme_init(theme_id_t id)
{
    if (id >= THEME_COUNT)
        id = THEME_DARK_BLUE;
    current_theme_id = id;
}

void theme_set(theme_id_t id)
{
    if (id >= THEME_COUNT)
        id = THEME_DARK_BLUE;
    current_theme_id = id;
}

theme_id_t theme_cycle(void)
{
    current_theme_id = (current_theme_id + 1) % THEME_COUNT;
    return current_theme_id;
}

theme_id_t theme_cycle_reverse(void)
{
    current_theme_id = (current_theme_id + THEME_COUNT - 1) % THEME_COUNT;
    return current_theme_id;
}

const theme_t *theme_get(void)
{
    return &themes[current_theme_id];
}

uint16_t theme_heat(uint8_t level)
{
    /* Index palette generation only. Invert the ramp on a white page. */
    unsigned r=level>>3,g=level>>2,b=level>>3;
    switch (current_theme_id) {
    case THEME_CLASSIC_GREEN: return (r/4<<11)|(g<<5)|(b/4);
    case THEME_NIGHT_RED: return (r<<11)|((g*g/128)<<5);
    case THEME_HIGH_CONTRAST: return ((31-r)<<11)|((63-g)<<5)|(31-b/2);
    default: {
        unsigned t=level&63;
        if (level<64) return t/2;
        if (level<128) return (t<<5)|31;
        if (level<192) return ((t/2)<<11)|(63<<5)|(31-t/2);
        return (31<<11)|((63-t)<<5);
    }
    }
}

theme_id_t theme_get_id(void)
{
    return current_theme_id;
}
