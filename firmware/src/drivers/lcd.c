/*
 * FNIRSI 2C53T LCD Driver - ST7789V
 *
 * Extracted from firmware V1.2.0 (APP_2C53T_V1.2.0_251015.bin)
 *
 * Init sequence disassembled from address 0x08023D66 in the firmware binary.
 * FSMC configuration extracted from address 0x08023C02.
 * GPIO configuration extracted from address 0x08023B00 area.
 *
 * Hardware interface:
 *   MCU: AT32F403A (ARM Cortex-M4F @ 240MHz, HCLK undivided)
 *   LCD: ST7789V, 2.8" 320x240, 16-bit parallel bus
 *   EXMC Bank 0 (NE1): base address 0x60000000
 *   Command register: 0x6001FFFE (RS/DCX = A17 = low)
 *   Data register:    0x60020000 (RS/DCX = A17 = high)
 */

#include "lcd.h"
#ifdef DISPLAY_PIPELINE
#ifndef LCD_HOST_BUS
#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "task.h"
#endif
#include "presenter.h"
#include <string.h>
#endif

/* Every store to the panel goes through these two. On the target they are
 * the plain EXMC stores; a host build (tests/test_lcd_shadow.c) defines
 * LCD_HOST_BUS and routes them into an ST7789 model, so the window cache and
 * the blit paths are checked against what the panel would show. */
#ifdef LCD_HOST_BUS
void lcd_host_bus_cmd(uint16_t v);
void lcd_host_bus_dat(uint16_t v);
#define LCD_BUS_CMD(v) lcd_host_bus_cmd((uint16_t)(v))
#define LCD_BUS_DAT(v) lcd_host_bus_dat((uint16_t)(v))
#define LCD_BUS_READ() ((uint16_t)0u)
#else
#define LCD_BUS_CMD(v) (*LCD_CMD_ADDR = (uint16_t)(v))
#define LCD_BUS_DAT(v) (*LCD_DATA_ADDR = (uint16_t)(v))
#define LCD_BUS_READ() (*LCD_DATA_ADDR)
#endif

#include <stdbool.h>

/* Share the fixed-cell glyphs with the CAN view. This low-level renderer
 * remains usable on the fault screen without the display task or heap. */
#define FONT_MONO_DEFINE
#include "../fonts/can_font.h"
#include "../fonts/font_blend.h"

/* ========================================================================
 * Low-level LCD register access
 * ======================================================================== */

/* Small delay between LCD command/data writes for AT32 @ 240MHz */
static inline void lcd_bus_delay(void) {
    volatile uint32_t i = 50;
    while (i--) __asm volatile("nop");
}

static uint8_t lcd_shadow[LCD_SHADOW_HEIGHT][LCD_SHADOW_STRIDE];
static uint16_t lcd_shadow_page;
static uint16_t lcd_shadow_x;
static uint16_t lcd_shadow_y;
static uint16_t lcd_shadow_w;
static uint16_t lcd_shadow_last_color;
static uint8_t lcd_shadow_last_index;
static bool lcd_shadow_last_valid;

static const uint16_t lcd_shadow_palette[16] = {
    COLOR_BLACK,
    COLOR_WHITE,
    COLOR_RED,
    COLOR_GREEN,
    COLOR_BLUE,
    COLOR_YELLOW,
    COLOR_CYAN,
    COLOR_MAGENTA,
    COLOR_DARK_GRAY,
    COLOR_GRAY,
    COLOR_ORANGE,
    COLOR_UI_TEXT,
    COLOR_SELECTED_BG,
    COLOR_GRID,
    COLOR_GRID_CENTER,
    COLOR_UI_BG,
};

/* The LCD bus cannot reliably read GRAM. For translucent edges over an
 * existing trace use its nearest colour in the indexed screenshot shadow. */
uint16_t lcd_shadow_pixel(uint16_t x, uint16_t y)
{
    if (x>=LCD_WIDTH || y<lcd_shadow_page || y-lcd_shadow_page>=LCD_SHADOW_HEIGHT)
        return COLOR_BLACK;
    unsigned packed=lcd_shadow[y-lcd_shadow_page][x>>1];
    return lcd_shadow_palette[(x&1) ? packed&15 : packed>>4];
}

/* Nearest-palette lookups, cached. Text alternates two colours per glyph
 * row, so a one-entry cache missed on nearly every pixel and paid the
 * 16-colour search each time (2026-12-16). Direct-mapped by a hash of the
 * colour; an entry holds the colour + 1 so zero means empty. */
#define LCD_SHADOW_CACHE 16u
static uint32_t lcd_shadow_cache_key[LCD_SHADOW_CACHE];
static uint8_t  lcd_shadow_cache_idx[LCD_SHADOW_CACHE];

static uint8_t lcd_shadow_palette_search(uint16_t color);

static uint8_t lcd_shadow_palette_index(uint16_t color)
{
    if (lcd_shadow_last_valid && color == lcd_shadow_last_color) {
        return lcd_shadow_last_index;
    }
    const uint32_t slot = ((uint32_t)color ^ (color >> 5) ^ (color >> 11)) & (LCD_SHADOW_CACHE - 1u);
    uint8_t idx;
    if (lcd_shadow_cache_key[slot] == (uint32_t)color + 1u) {
        idx = lcd_shadow_cache_idx[slot];
    } else {
        idx = lcd_shadow_palette_search(color);
        lcd_shadow_cache_key[slot] = (uint32_t)color + 1u;
        lcd_shadow_cache_idx[slot] = idx;
    }
    lcd_shadow_last_color = color;
    lcd_shadow_last_index = idx;
    lcd_shadow_last_valid = true;
    return idx;
}

static uint8_t lcd_shadow_palette_search(uint16_t color)
{

    uint8_t best = 0;
    uint32_t best_dist = 0xFFFFFFFFu;
    int32_t r = (int32_t)((color >> 11) & 0x1F);
    int32_t g = (int32_t)((color >> 5) & 0x3F);
    int32_t b = (int32_t)(color & 0x1F);

    for (uint8_t i = 0; i < 16; i++) {
        uint16_t p = lcd_shadow_palette[i];
        int32_t pr = (int32_t)((p >> 11) & 0x1F);
        int32_t pg = (int32_t)((p >> 5) & 0x3F);
        int32_t pb = (int32_t)(p & 0x1F);
        int32_t dr = r - pr;
        int32_t dg = g - pg;
        int32_t db = b - pb;
        uint32_t dist = (uint32_t)(dr * dr * 4 + dg * dg + db * db * 4);

        if (dist < best_dist) {
            best_dist = dist;
            best = i;
            if (dist == 0) break;
        }
    }
    return best;
}

/* Where the next pixel of the current window lands, and how many are left.
 * Stepped per pixel, as the panel's own address counter is. */
static uint16_t lcd_shadow_cx;
static uint16_t lcd_shadow_cy;
static uint32_t lcd_shadow_left;

static void lcd_shadow_write_pixel(uint16_t color)
{
    if (lcd_shadow_left == 0) return;
    lcd_shadow_left--;

    const uint16_t x = lcd_shadow_cx;
    const uint16_t y = lcd_shadow_cy;
    if (++lcd_shadow_cx >= (uint16_t)(lcd_shadow_x + lcd_shadow_w)) {
        lcd_shadow_cx = lcd_shadow_x;
        lcd_shadow_cy++;
    }

    if (x >= LCD_WIDTH || y < lcd_shadow_page ||
        y >= (uint16_t)(lcd_shadow_page + LCD_SHADOW_HEIGHT)) {
        return;
    }

    uint16_t shadow_y = (uint16_t)(y - lcd_shadow_page);
    uint8_t idx = lcd_shadow_palette_index(color);
    uint8_t *cell = &lcd_shadow[shadow_y][x >> 1];

    if ((x & 1U) == 0) {
        *cell = (uint8_t)((*cell & 0x0FU) | (idx << 4));
    } else {
        *cell = (uint8_t)((*cell & 0xF0U) | idx);
    }
}

/* The shadow side of lcd_fill_rect(): one palette lookup, then whole bytes
 * (two pixels each) per row. Same result as w*h lcd_shadow_write_pixel()
 * calls, which cost ~5x the bus write they shadow. Clipped as that is. */
static void lcd_shadow_fill(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    lcd_shadow_left = 0;            /* the window is used up */
    if (w == 0 || h == 0) return;
    uint32_t x1 = (uint32_t)x + w;  /* exclusive */
    if (x1 > LCD_WIDTH) x1 = LCD_WIDTH;
    uint32_t y0 = y, y1 = (uint32_t)y + h;
    if (y0 < lcd_shadow_page) y0 = lcd_shadow_page;
    if (y1 > (uint32_t)lcd_shadow_page + LCD_SHADOW_HEIGHT) y1 = (uint32_t)lcd_shadow_page + LCD_SHADOW_HEIGHT;
    if (x >= x1 || y0 >= y1) return;

    const uint8_t idx = lcd_shadow_palette_index(color);
    const uint8_t both = (uint8_t)((idx << 4) | idx);
    for (uint32_t yy = y0; yy < y1; yy++) {
        uint8_t *row = lcd_shadow[yy - lcd_shadow_page];
        uint32_t xx = x;
        if (xx & 1u) {              /* odd start: low nibble of its byte */
            row[xx >> 1] = (uint8_t)((row[xx >> 1] & 0xF0u) | idx);
            xx++;
        }
        for (; xx + 1u < x1; xx += 2u) row[xx >> 1] = both;
        if (xx < x1) {              /* even end: high nibble */
            row[xx >> 1] = (uint8_t)((row[xx >> 1] & 0x0Fu) | (uint8_t)(idx << 4));
        }
    }
}

/* The shadow side of lcd_blit_rect(): same result as one
 * lcd_shadow_write_pixel() per pixel, without the per-pixel cursor, and with
 * the "same colour as the last pixel" test inline, so a run (a column's
 * black, then its bar) never calls the palette lookup. Per pixel through
 * lcd_write_data() this cost ~4x the bus write (2026-12-16, `ui lcdbench`). */
static void lcd_shadow_blit(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                            const uint16_t *pixels, uint16_t src_w)
{
    lcd_shadow_left = 0;            /* the window is used up */
    uint32_t r0 = 0, r1 = h;
    if (y < lcd_shadow_page) r0 = (uint32_t)(lcd_shadow_page - y);
    if ((uint32_t)y + h > (uint32_t)lcd_shadow_page + LCD_SHADOW_HEIGHT)
        r1 = (uint32_t)lcd_shadow_page + LCD_SHADOW_HEIGHT - y;
    uint32_t cw = w;
    if ((uint32_t)x + cw > LCD_WIDTH) cw = LCD_WIDTH - x;

    uint32_t last_c = 0x10000u;     /* no RGB565 value: the first pixel looks up */
    uint32_t last_i = 0;
    for (uint32_t r = r0; r < r1; r++) {
        uint8_t *row = lcd_shadow[(uint32_t)y + r - lcd_shadow_page];
        const uint16_t *src = pixels + r * src_w;
        for (uint32_t c = 0; c < cw; c++) {
            const uint32_t col = src[c];
            if (col != last_c) {
                last_c = col;
                last_i = lcd_shadow_palette_index((uint16_t)col);
            }
            const uint32_t xx = x + c;
            uint8_t *cell = &row[xx >> 1];
            *cell = (xx & 1u) ? (uint8_t)((*cell & 0xF0u) | last_i)
                              : (uint8_t)((*cell & 0x0Fu) | (last_i << 4));
        }
    }
}

const uint8_t *lcd_shadow_bits(void)
{
    return &lcd_shadow[0][0];
}

void lcd_shadow_clear(void)
{
    for (uint32_t y = 0; y < LCD_SHADOW_HEIGHT; y++) {
        for (uint32_t x = 0; x < LCD_SHADOW_STRIDE; x++) {
            lcd_shadow[y][x] = 0;
        }
    }
    lcd_shadow_last_color = 0;
    lcd_shadow_last_index = 0;
    lcd_shadow_last_valid = false;
    for (uint32_t i = 0; i < LCD_SHADOW_CACHE; i++) lcd_shadow_cache_key[i] = 0;
}

void lcd_shadow_set_page(uint16_t y)
{
    (void)y;
    lcd_shadow_page = 0;
    lcd_shadow_clear();
}

uint16_t lcd_shadow_page_y(void)
{
    return lcd_shadow_page;
}

/* lcd_set_window() skips CASET or RASET when the range has not changed
 * since the window before. Any command sent from outside it (init, reset,
 * MADCTL, ...) may have changed the panel's ranges, so forget them. */
static bool lcd_win_valid;
static uint16_t lcd_win_x0, lcd_win_x1, lcd_win_y0, lcd_win_y1;

#ifdef DISPLAY_PIPELINE
/* AT32F403A RM section 9.3.1: M2M software request, memory increment,
 * fixed peripheral address, 16-bit each, no circular mode. The XMC
 * address is the same A17=1 halfword as CPU pixel writes. Channel 4
 * remains dedicated to the DAC and CAN owns DMA1. No controller reset,
 * DMA mux writes or interrupt required: compose the next strip while
 * this one drains, then poll only at a bus ownership boundary. */
#define PANEL_DMA DMA2_CHANNEL1
static struct {
    uint16_t data[2][LCD_WIDTH];
    unsigned index;
    present_rect_t rect;
    uint32_t started;
    TaskHandle_t owner;
    bool pending, failed;
} tx;

void lcd_dma_enable(int enabled)
{
    lcd_dma_drain();
    tx.owner=NULL;
    if (!enabled || tx.failed) return;
    crm_periph_clock_enable(CRM_DMA2_PERIPH_CLOCK,TRUE);
    if (!(PANEL_DMA->ctrl & 1u)) tx.owner=xTaskGetCurrentTaskHandle();
}

void lcd_dma_drain(void)
{
    if (!tx.pending) return;
    /* A 320-pixel transfer needs tens of us. Bound even a stalled DWT
     * during debug or takeover. Status bit 1 is FDT, bit 3 is DTERR. */
#ifdef LCD_HOST_BUS
    lcd_host_dma_complete(tx.data[tx.index],PANEL_DMA->dtcnt);
#endif
    unsigned limit=32000;
    while (!(DMA2->sts & 10u) && --limit) {}
    uint32_t flags=DMA2->sts;
    PANEL_DMA->ctrl=0;
    __DSB();
    DMA2->clr=15u;
    tx.pending=false;
    const present_rect_t r=tx.rect;
    const uint16_t *src=tx.data[tx.index];
    uint32_t elapsed=DWT->CYCCNT-tx.started;
    display_stats.busy_cycles+=elapsed;
    if (elapsed>display_stats.transfer_max) display_stats.transfer_max=elapsed;
    if ((flags & 10u)!=2u) {
        /* Reissue the complete window, not the unknown untransferred tail. */
        tx.failed=true;
        tx.owner=NULL;
        ++display_stats.faults;
        lcd_win_valid=false;
        lcd_blit_rect(r.x,r.y,r.w,r.h,src);
        return;
    }
    lcd_shadow_blit(r.x,r.y,r.w,r.h,src,r.w);
    lcd_stat_px+=(uint32_t)r.w*r.h;
}

static bool lcd_submit(present_rect_t r,const uint16_t *pixels)
{
    unsigned n=(unsigned)r.w*r.h;
    /* On the board, columns hit 55 fps with combined CPU shadow and
     * panel stores versus 30 fps via DMA plus a separate shadow walk. */
    if (r.w==1 && !display_force_dma) return false;
    if (n<56 || n>LCD_WIDTH || !tx.owner || display_no_dma ||
        __get_IPSR() || xTaskGetCurrentTaskHandle()!=tx.owner) return false;
    unsigned next=tx.index^1u;
    memcpy(tx.data[next],pixels,n*sizeof *pixels);
    lcd_dma_drain();
    if (tx.failed || (PANEL_DMA->ctrl&1u)) return false;
    lcd_set_window(r.x,r.y,r.w,r.h);
    tx.index=next;
    tx.rect=r;
    DMA2->clr=15u;
    PANEL_DMA->paddr=(uint32_t)(uintptr_t)LCD_DATA_ADDR;
    PANEL_DMA->maddr=(uint32_t)(uintptr_t)tx.data[next];
    PANEL_DMA->dtcnt=n;
    tx.started=DWT->CYCCNT;
    __DSB();
    PANEL_DMA->ctrl=(1u<<14)|(1u<<10)|(1u<<8)|(1u<<7)|(1u<<4)|1u;
    tx.pending=true;
    ++display_stats.dma;
    return true;
}

/* ST7789V v1.3 RDDMADCTL, RDDCOLMOD and GSCAN. Consume the dummy
 * transfer then D7:0 MSB first. Never issue reads in an open RAMWR.
 * The volatile delay also gives the panel time to release the bus. */
unsigned lcd_read_register(unsigned cmd,unsigned count)
{
    lcd_write_cmd((uint8_t)cmd);
    (void)LCD_BUS_READ();
    lcd_bus_delay();
    unsigned result=0;
    while (count--) {
        result=(result<<8)|(LCD_BUS_READ()&255u);
        lcd_bus_delay();
    }
    return result;
}
#endif

void lcd_write_cmd(uint8_t cmd)
{
#ifdef DISPLAY_PIPELINE
    lcd_dma_drain();
#endif
    lcd_win_valid = false;
    LCD_BUS_CMD(cmd);
    lcd_bus_delay();
}

volatile uint32_t lcd_stat_px;
volatile uint32_t lcd_stat_win;

void lcd_write_data(uint16_t data)
{
    LCD_BUS_DAT(data);
    lcd_stat_px++;
    lcd_shadow_write_pixel(data);
}

void lcd_write_data8(uint8_t data)
{
    LCD_BUS_DAT(data);
    lcd_bus_delay();
}

uint16_t lcd_read_data(void)
{
    return LCD_BUS_READ();
}

/* ========================================================================
 * GPIO initialization for EXMC pins
 *
 * Configures GPIO Port D and Port E pins to Alternate Function Push-Pull
 * for the 16-bit EXMC interface.
 *
 * GD32F307 EXMC pin mapping (16-bit data mode):
 *   Port D: D0(PD14), D1(PD15), D2(PD0), D3(PD1), D4-D7 via PE,
 *           D13(PD8), D14(PD9), D15(PD10)
 *           NWE(PD5), NOE(PD4), NE1(PD7)
 *           A17(PD12) - used as RS/DCX for LCD command/data select
 *   Port E: D4(PE7), D5(PE8), D6(PE9), D7(PE10), D8(PE11),
 *           D9(PE12), D10(PE13), D11(PE14), D12(PE15)
 *
 * Extracted from firmware at 0x08023B00 area (calls to gpio_configure_pins).
 * ======================================================================== */
void lcd_gpio_init(void)
{
    /* Enable clocks for GPIOD, GPIOE, AFIO/IOMUX, and EXMC */
    RCU_APB2EN |= RCU_APB2EN_PDEN | RCU_APB2EN_PEEN | RCU_APB2EN_AFEN;
    RCU_AHBEN  |= RCU_AHBEN_EXMC;

    /*
     * Configure Port D pins for EXMC (AF Push-Pull, 50MHz):
     * CRL (pins 0-7): PD0, PD1 = D2,D3; PD4 = NOE; PD5 = NWE; PD7 = NE1
     * CRH (pins 8-15): PD8-10 = D13-D15; PD12 = A17 (RS); PD14,PD15 = D0,D1
     *
     * The firmware configures these via the gpio_configure_pins helper
     * (FUN_080302fc) which takes a GPIO base and a 32-bit config word.
     */
    uint32_t crl, crh;

    /* Port D CRL: pins 0,1,4,5,7 as AF-PP 50MHz */
    crl = GPIOD_CRL;
    crl &= ~(0xF << 0);   /* PD0 */
    crl |=  (GPIO_AF_PP_50MHZ << 0);
    crl &= ~(0xF << 4);   /* PD1 */
    crl |=  (GPIO_AF_PP_50MHZ << 4);
    crl &= ~(0xF << 16);  /* PD4 */
    crl |=  (GPIO_AF_PP_50MHZ << 16);
    crl &= ~(0xF << 20);  /* PD5 */
    crl |=  (GPIO_AF_PP_50MHZ << 20);
    crl &= ~(0xF << 28);  /* PD7 */
    crl |=  (GPIO_AF_PP_50MHZ << 28);
    GPIOD_CRL = crl;

    /* Port D CRH: pins 8,9,10,12,14,15 as AF-PP 50MHz */
    crh = GPIOD_CRH;
    crh &= ~(0xF << 0);   /* PD8 */
    crh |=  (GPIO_AF_PP_50MHZ << 0);
    crh &= ~(0xF << 4);   /* PD9 */
    crh |=  (GPIO_AF_PP_50MHZ << 4);
    crh &= ~(0xF << 8);   /* PD10 */
    crh |=  (GPIO_AF_PP_50MHZ << 8);
    crh &= ~(0xF << 16);  /* PD12 (A17 = RS) */
    crh |=  (GPIO_AF_PP_50MHZ << 16);
    crh &= ~(0xF << 24);  /* PD14 */
    crh |=  (GPIO_AF_PP_50MHZ << 24);
    crh &= ~(0xF << 28);  /* PD15 */
    crh |=  (GPIO_AF_PP_50MHZ << 28);
    GPIOD_CRH = crh;

    /* Port E CRL: PE7 as AF-PP 50MHz */
    crl = GPIOE_CRL;
    crl &= ~(0xF << 28);  /* PE7 */
    crl |=  (GPIO_AF_PP_50MHZ << 28);
    GPIOE_CRL = crl;

    /* Port E CRH: PE8-PE15 as AF-PP 50MHz */
    GPIOE_CRH = 0xBBBBBBBB;  /* All 8 pins: AF push-pull 50MHz */
}

/* ========================================================================
 * EXMC/FSMC bus timing configuration
 *
 * Extracted from firmware at 0x08023C02:
 *   SNCTL0  = 0x5010 (16-bit bus, SRAM mode, write enable, extended mode)
 *   SNTCFG0 = 0x02020424 (read timing: ADDSET=4, ADDHLD=2, DATAST=4)
 *   SNWTCFG0 = 0x00000202 (write timing: ADDSET=2, DATAST=2)
 *
 * Then SNCTL0 bit 0 (NRBKEN) is set to enable the bank. The write timing
 * here is LCD_EXMC_WRITE_TIMING instead of stock's 0x202 (see lcd.h).
 * ======================================================================== */
void lcd_fsmc_init(void)
{
    /*
     * EXMC Bank 0 control register (SNCTL0):
     * Bit 4-5: MWID = 01 (16-bit data bus)
     * Bit 12:  WREN = 1  (write operations enabled)
     * Bit 14:  EXTMOD = 1 (separate read/write timing)
     * Bit 0:   NRBKEN = 0 (bank not yet enabled)
     */
    EXMC_SNCTL0 = 0x00005010;

    EXMC_SNTCFG0 = LCD_EXMC_READ_TIMING;

    /*
     * Write timing register (SNWTCFG0, used when EXTMOD=1). Stock writes
     * 0x00000202 (ADDSET 2 + DATAST 2 = 17ns at 240 MHz), below the
     * ST7789V's 66ns write cycle; see LCD_EXMC_WRITE_TIMING in lcd.h.
     */
    EXMC_SNWTCFG0 = LCD_EXMC_WRITE_TIMING;

    /* Enable EXMC Bank 0 */
    EXMC_SNCTL0 |= 0x0001;
}

/* ========================================================================
 * ST7789V initialization sequence
 *
 * Extracted from firmware binary at address 0x08023D66 - 0x08023F5A.
 * Each command was identified by tracing strh writes to 0x6001FFFE (cmd)
 * and 0x60020000 (data) in the disassembled Thumb-2 code.
 * ======================================================================== */
void lcd_init(void)
{
    /* Step 1: Configure hardware interface */
    lcd_gpio_init();
    lcd_fsmc_init();

    /* Step 2: Software reset and wake from sleep */
    lcd_write_cmd(ST7789_SLPOUT);   /* 0x11: Sleep Out */
    delay_ms(120);                   /* Firmware uses timer-based delay ~120ms */

    /* Step 3: Memory Access Control (MADCTL 0x36)
     * Initial value: 0x00 (portrait mode, set to landscape later)
     * Firmware first writes 0x00, then reconfigures to 0xA0 after init */
    lcd_write_cmd(ST7789_MADCTL);
    lcd_write_data8(0x00);

    /* Step 4: Interface Pixel Format (COLMOD 0x3A)
     * 0x55 = 16-bit/pixel RGB565 for both RGB and MCU interfaces */
    lcd_write_cmd(ST7789_COLMOD);
    lcd_write_data8(0x55);

    /* Step 5: Porch Control (0xB2)
     * Back porch=0x0C, Front porch=0x0C, separate porch=disabled,
     * Back porch idle=0x33, Front porch idle=0x33 */
    lcd_write_cmd(ST7789_PORCHCTRL);
    lcd_write_data8(0x0C);
    lcd_write_data8(0x0C);
    lcd_write_data8(0x00);
    lcd_write_data8(0x33);
    lcd_write_data8(0x33);

    /* Step 6: Gate Control (0xB7)
     * VGH=14.06V, VGL=-8.87V */
    lcd_write_cmd(ST7789_GATECTRL);
    lcd_write_data8(0x46);

    /* Step 7: VCOM Setting (0xBB)
     * VCOM = 0.9V */
    lcd_write_cmd(ST7789_VCOMS);
    lcd_write_data8(0x1B);

    /* Step 8: LCM Control (0xC0)
     * XOR control for gate/source scan direction */
    lcd_write_cmd(ST7789_LCMCTRL);
    lcd_write_data8(0x2C);

    /* Step 9: VDV and VRH Command Enable (0xC2)
     * Enable VDV/VRH register setting */
    lcd_write_cmd(ST7789_VDVVRHEN);
    lcd_write_data8(0x01);

    /* Step 10: VRH Set (0xC3)
     * VAP(GVDD) = 4.0V, VAN(GVCL) = -4.0V */
    lcd_write_cmd(ST7789_VRHS);
    lcd_write_data8(0x0F);

    /* Step 11: VDV Set (0xC4)
     * VDV = 0V */
    lcd_write_cmd(ST7789_VDVS);
    lcd_write_data8(0x20);

    /* Step 12: Frame Rate Control (0xC6)
     * 0x0F = 60Hz frame rate */
    lcd_write_cmd(ST7789_FRCTRL2);
    lcd_write_data8(0x0F);

    /* Step 13: Power Control 1 (0xD0)
     * AVDD=6.8V, AVCL=-4.8V, VDS=2.3V */
    lcd_write_cmd(ST7789_PWCTRL1);
    lcd_write_data8(0xA4);
    lcd_write_data8(0xA1);

    /* Step 14: Unknown command 0xD6
     * Not in standard ST7789V datasheet; may be ST7789V2 extension
     * or undocumented register for display optimization */
    lcd_write_cmd(0xD6);
    lcd_write_data8(0xA1);

    /* Step 15: Positive Gamma Control (0xE0) - 14 parameters */
    lcd_write_cmd(ST7789_PVGAMCTRL);
    lcd_write_data8(0xF0);
    lcd_write_data8(0x00);
    lcd_write_data8(0x06);
    lcd_write_data8(0x04);
    lcd_write_data8(0x05);
    lcd_write_data8(0x05);
    lcd_write_data8(0x31);
    lcd_write_data8(0x44);
    lcd_write_data8(0x48);
    lcd_write_data8(0x36);
    lcd_write_data8(0x12);
    lcd_write_data8(0x12);
    lcd_write_data8(0x2B);
    lcd_write_data8(0x34);

    /* Step 16: Negative Gamma Control (0xE1) - 14 parameters */
    lcd_write_cmd(ST7789_NVGAMCTRL);
    lcd_write_data8(0xF0);
    lcd_write_data8(0x0B);
    lcd_write_data8(0x0F);
    lcd_write_data8(0x0F);
    lcd_write_data8(0x0D);
    lcd_write_data8(0x26);
    lcd_write_data8(0x31);
    lcd_write_data8(0x43);
    lcd_write_data8(0x47);
    lcd_write_data8(0x38);
    lcd_write_data8(0x14);
    lcd_write_data8(0x14);
    lcd_write_data8(0x2C);
    lcd_write_data8(0x32);

    /* Step 17: Display On */
    lcd_write_cmd(ST7789_DISPON);

    /* Step 18: Set landscape orientation
     * MADCTL = 0xA0: MY=1, MX=0, MV=1, RGB order
     * This rotates the display to 320 wide x 240 tall */
    lcd_write_cmd(ST7789_MADCTL);
    lcd_write_data8(LCD_MADCTL_LANDSCAPE);

    /* Step 19: Set full-screen window and clear
     * Column address: 0 to 319
     * Row address: 0 to 239 */
    lcd_set_window(0, 0, LCD_WIDTH, LCD_HEIGHT);

    /* Clear screen to black */
    lcd_clear(COLOR_BLACK);

    /* Post-init delay */
    delay_ms(100);
}

/* ========================================================================
 * Drawing window control
 *
 * Sets the rectangular area for subsequent pixel writes.
 * After calling lcd_set_window(), pixels written via lcd_write_data()
 * will fill the window left-to-right, top-to-bottom, wrapping at edges.
 *
 * The firmware stores column/page address commands in a config struct
 * at 0x20008340:
 *   [0x0A] = 0x2A (CASET)
 *   [0x0C] = 0x2B (RASET)
 *   [0x08] = 0x2C (RAMWR)
 * ======================================================================== */
void lcd_set_window(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
#ifdef DISPLAY_PIPELINE
    lcd_dma_drain();
#endif
    uint16_t x_end = x + w - 1;
    uint16_t y_end = y + h - 1;
    lcd_stat_win++;

    /* Straight bus writes, no lcd_bus_delay(): the EXMC write timing
     * (LCD_EXMC_WRITE_TIMING, 67 ns a write) already meets the ST7789V's
     * write cycle for commands as for pixels, and pixels have never had a
     * delay. The delay cost 32 us a window, most of a full repaint
     * (2026-12-16, `ui lcdbench`). lcd_write_cmd() keeps it for init. */

    /* Column Address Set (0x2A): start_col[15:8], start_col[7:0],
     *                            end_col[15:8], end_col[7:0]
     * Skipped when unchanged: the panel keeps it, and RAMWR below restarts
     * at the start column either way. */
    if (!lcd_win_valid || x != lcd_win_x0 || x_end != lcd_win_x1) {
        LCD_BUS_CMD(ST7789_CASET);
        LCD_BUS_DAT((uint16_t)(x >> 8));
        LCD_BUS_DAT((uint16_t)(x & 0xFF));
        LCD_BUS_DAT((uint16_t)(x_end >> 8));
        LCD_BUS_DAT((uint16_t)(x_end & 0xFF));
    }

    /* Row Address Set (0x2B): start_row[15:8], start_row[7:0],
     *                         end_row[15:8], end_row[7:0] */
    if (!lcd_win_valid || y != lcd_win_y0 || y_end != lcd_win_y1) {
        LCD_BUS_CMD(ST7789_RASET);
        LCD_BUS_DAT((uint16_t)(y >> 8));
        LCD_BUS_DAT((uint16_t)(y & 0xFF));
        LCD_BUS_DAT((uint16_t)(y_end >> 8));
        LCD_BUS_DAT((uint16_t)(y_end & 0xFF));
    }
    lcd_win_x0 = x; lcd_win_x1 = x_end;
    lcd_win_y0 = y; lcd_win_y1 = y_end;
    lcd_win_valid = true;

    /* Memory Write (0x2C): subsequent data writes go to framebuffer */
    LCD_BUS_CMD(ST7789_RAMWR);

    lcd_shadow_x = x;
    lcd_shadow_y = y;
    lcd_shadow_w = w;
    lcd_shadow_cx = x;
    lcd_shadow_cy = y;
    lcd_shadow_left = (w == 0 || h == 0) ? 0u : (uint32_t)w * h;
}

/* ========================================================================
 * Drawing primitives
 * ======================================================================== */

uint16_t lcd_clip_bottom = LCD_HEIGHT;

/* Keep LCD RAM under an opaque popup untouched, including when a live
 * strip crosses it. Display caches are invalidated when it is uncovered. */
static struct { uint16_t left,top,right,bottom; } cover;
void lcd_protect(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
#ifdef DISPLAY_PIPELINE
    lcd_dma_drain();
#endif
    cover.left=x; cover.top=y; cover.right=x+w; cover.bottom=y+h;
}

static inline bool covered(unsigned x,unsigned y,unsigned w,unsigned h)
{
    return x<cover.right && x+w>cover.left && y<cover.bottom && y+h>cover.top;
}

#ifdef DISPLAY_PIPELINE
/* Every waterfall scan line is an indexed full-width row repeated h
 * times. Quantize the palette once, then write packed shadow bytes from
 * pairs of intensities. No nearest-colour search in the inner loop. */
void lcd_index_palette(const uint16_t *colors,uint8_t *shadow)
{
    for (unsigned i=0;i<256;i++) shadow[i]=lcd_shadow_palette_index(colors[i]);
}

void lcd_index_rows(uint16_t y,uint16_t h,const uint8_t *row,
                    const uint16_t *colors,const uint8_t *shadow)
{
    if (!h || y>=lcd_clip_bottom) return;
    if (h>lcd_clip_bottom-y) h=lcd_clip_bottom-y;
    if (covered(0,y,LCD_WIDTH,h)) {
        for (unsigned r=y; r<y+h; ++r) {
            unsigned start=0;
            while (start<LCD_WIDTH) {
                unsigned end=LCD_WIDTH;
                if (r>=cover.top && r<cover.bottom && start<cover.right) {
                    if (start>=cover.left) { start=cover.right; continue; }
                    end=cover.left;
                }
                lcd_set_window(start,r,end-start,1);
                for (;start<end;start++) lcd_write_data(colors[row[start]]);
            }
        }
        return;
    }
    lcd_set_window(0,y,LCD_WIDTH,h);
    for (unsigned r=0;r<h;r++) {
        uint8_t *dst=lcd_shadow[y+r];
        for (unsigned x=0;x<LCD_WIDTH;x+=2) {
            unsigned a=row[x],b=row[x+1];
            LCD_BUS_DAT(colors[a]);
            LCD_BUS_DAT(colors[b]);
            *dst++=(shadow[a]<<4)|shadow[b];
        }
    }
    lcd_shadow_left=0;
    lcd_stat_px+=LCD_WIDTH*h;
}
#endif

void lcd_set_pixel(uint16_t x, uint16_t y, uint16_t color)
{
    if (x >= LCD_WIDTH || y >= lcd_clip_bottom || covered(x,y,1,1)) return;
    lcd_set_window(x, y, 1, 1);
    lcd_write_data(color);
}

static void draw_piece(uint16_t x,uint16_t y,uint16_t w,uint16_t h,
                       const uint16_t *pixels,uint16_t stride,uint16_t color);

/* The original stride is needed for either side of a clipped blit. */
static void draw_around(uint16_t x,uint16_t y,uint16_t w,uint16_t h,
                        const uint16_t *p,uint16_t stride,uint16_t color)
{
    unsigned top=cover.top>y ? cover.top : y;
    unsigned bottom=cover.bottom<y+h ? cover.bottom : y+h;
    if (y<top) draw_piece(x,y,w,top-y,p,stride,color);
    if (bottom<y+h)
        draw_piece(x,bottom,w,y+h-bottom,p?p+(bottom-y)*stride:NULL,stride,color);
    if (p) p+=(top-y)*stride;
    if (x<cover.left) draw_piece(x,top,cover.left-x,bottom-top,p,stride,color);
    if (cover.right<x+w)
        draw_piece(cover.right,top,x+w-cover.right,bottom-top,p?p+(cover.right-x):NULL,stride,color);
}

void lcd_blit_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint16_t *pixels)
{
    if (pixels == 0) return;
    if (w == 0 || h == 0) return;
    if (x >= LCD_WIDTH || y >= lcd_clip_bottom) return;
    uint16_t src_w = w;
    if (w > LCD_WIDTH - x) w = LCD_WIDTH - x;
    if (h > lcd_clip_bottom - y) h = lcd_clip_bottom - y;
    if (w == 0 || h == 0) return;
    if (covered(x,y,w,h)) draw_around(x,y,w,h,pixels,src_w,0);
    else draw_piece(x,y,w,h,pixels,src_w,0);
}

static void draw_piece(uint16_t x,uint16_t y,uint16_t w,uint16_t h,
                       const uint16_t *pixels,uint16_t src_w,uint16_t color)
{
    if (!pixels) {
        lcd_set_window(x,y,w,h);
        uint32_t total=(uint32_t)w*h;
        lcd_stat_px+=total;
        while (total--) LCD_BUS_DAT(color);
        lcd_shadow_fill(x,y,w,h,color);
        return;
    }
#ifdef DISPLAY_PIPELINE
    if (w==src_w && lcd_submit((present_rect_t){x,y,w,h},pixels)) return;
#endif
    lcd_set_window(x, y, w, h);

    /* The bus first, in a tight loop, then the shadow in one pass: per
     * pixel through lcd_write_data() this cost ~3x the bus (2026-12-16). */
    if (w == 1u && lcd_shadow_page == 0u) {
        /* One column, the FFT and split views' shape: bus write and shadow
         * in one loop, stepping down the shadow a row at a time. Same
         * result as the general path below (tests/test_lcd_shadow.c). */
        const uint32_t odd = x & 1u;
        uint8_t *cell = &lcd_shadow[y][x >> 1];
        uint32_t last_c = 0x10000u, last_i = 0;
        for (uint16_t r = 0; r < h; r++) {
            const uint32_t c = pixels[(uint32_t)r * src_w];
#ifdef DISPLAY_PIPELINE
            /* Interleave shadow and XMC writes for flat runs. Keep the
             * two nibbles independent when adjacent columns differ. */
            if (src_w==1 && r+3<h && c==last_c && c==pixels[r+1] &&
                c==pixels[r+2] && c==pixels[r+3]) {
                uint8_t mask=odd?0xf0u:0x0fu;
                uint8_t value=odd?last_i:last_i<<4;
                for (unsigned k=0;k<4;k++) {
                    LCD_BUS_DAT(c);
                    *cell=(*cell&mask)|value;
                    cell+=LCD_SHADOW_STRIDE;
                }
                r+=3;
                continue;
            }
#endif
            LCD_BUS_DAT(c);
            if (c != last_c) {
                last_c = c;
                last_i = lcd_shadow_palette_index((uint16_t)c);
            }
            *cell = odd ? (uint8_t)((*cell & 0xF0u) | last_i)
                        : (uint8_t)((*cell & 0x0Fu) | (last_i << 4));
            cell += LCD_SHADOW_STRIDE;
        }
        lcd_stat_px += h;
        lcd_shadow_left = 0;
        return;
    }
    if (w == src_w) {               /* contiguous: one run, no row loop */
        const uint16_t *p = pixels;
        for (uint32_t n = (uint32_t)w * h; n; n--) LCD_BUS_DAT(*p++);
    } else {
        for (uint16_t row = 0; row < h; row++) {
            const uint16_t *src = pixels + (uint32_t)row * src_w;
            for (uint16_t col = 0; col < w; col++) {
                LCD_BUS_DAT(src[col]);
            }
        }
    }
    lcd_stat_px += (uint32_t)w * h;
    lcd_shadow_blit(x, y, w, h, pixels, src_w);
}

void lcd_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    if (x >= LCD_WIDTH || y >= lcd_clip_bottom) return;
    if (w > LCD_WIDTH - x) w = LCD_WIDTH - x;
    if (h > lcd_clip_bottom - y) h = lcd_clip_bottom - y;

    if (w == 0 || h == 0) return;

    if (covered(x,y,w,h)) draw_around(x,y,w,h,NULL,0,color);
    else draw_piece(x,y,w,h,NULL,0,color);
}

void lcd_write_pixels(const uint16_t *pixels, uint32_t count)
{
    /* No window setup here by design â€” the caller owns the window, which is
     * the entire point (see lcd.h). Writes go straight at the EXMC data
     * address with no bus delay, exactly like the lcd_fill_rect() inner loop. */
    lcd_stat_px += count;
    while (count--)
        LCD_BUS_DAT(*pixels++);
}

void lcd_clear(uint16_t color)
{
    lcd_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, color);
}

/* ========================================================================
 * Text rendering
 *
 * The original firmware loads fonts from the external SPI flash filesystem.
 * Font data is referenced via font_base_ptr (0x20001078) and
 * font_table_ptr (0x2000107C).
 *
 * For standalone use, we provide rendering with the embedded 8x16 font.
 * ======================================================================== */

void lcd_draw_char(uint16_t x, uint16_t y, char c, uint16_t fg, uint16_t bg)
{
    if (c < 0x20 || c > 0x7E) c = '?';
    if (x + FONT_WIDTH > LCD_WIDTH || y + FONT_HEIGHT > LCD_HEIGHT) return;

    uint16_t ink[16];
    coverage_palette(ink,bg,fg);
    lcd_set_window(x, y, FONT_WIDTH, FONT_HEIGHT);
    const uint8_t *glyph = c==' ' ? 0 : can_font[c-33];
    for (unsigned i=0;i<FONT_WIDTH*FONT_HEIGHT/2;i++) {
        unsigned pair=glyph ? glyph[i] : 0;
        lcd_write_data(ink[pair>>4]);
        lcd_write_data(ink[pair&15]);
    }
}

void lcd_draw_string(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg)
{
    while (*str) {
        if (x + FONT_WIDTH > LCD_WIDTH) {
            x = 0;
            y += FONT_HEIGHT;
            if (y + FONT_HEIGHT > LCD_HEIGHT) return;
        }
        lcd_draw_char(x, y, *str, fg, bg);
        x += FONT_WIDTH;
        str++;
    }
}

/* ========================================================================
 * Display control
 * ======================================================================== */

void lcd_display_on(void)
{
    lcd_write_cmd(ST7789_DISPON);
}

void lcd_display_off(void)
{
    lcd_write_cmd(ST7789_DISPOFF);
}

void lcd_set_orientation(uint8_t madctl)
{
    lcd_write_cmd(ST7789_MADCTL);
    lcd_write_data8(madctl);
}

void lcd_set_brightness(uint8_t level)
{
    /*
     * Backlight control depends on hardware wiring.
     * The 2C53T may use:
     *   - A GPIO pin with PWM for backlight dimming
     *   - FPGA command 0x38 for brightness (from 1013D documentation)
     *
     * TODO: Determine actual backlight control method from hardware.
     * For now, this is a placeholder.
     */
    (void)level;
}

/*
 * Hardware reset is optional - depends on whether RST pin is connected
 * to a GPIO. Many designs tie RST to the MCU reset or to a pull-up.
 */
void lcd_reset(void)
{
    /*
     * If a GPIO is connected to the LCD RST pin:
     *   gpio_set_pin(LCD_RST_PORT, LCD_RST_PIN, 0);  // RST low
     *   delay_ms(10);
     *   gpio_set_pin(LCD_RST_PORT, LCD_RST_PIN, 1);  // RST high
     *   delay_ms(120);
     *
     * Stock V1.2.0 uses PD6 for this (its gpio init configures PD6 as an
     * output on its own; high-low-high at 0x0802AC5A / 0x0802ACB2 /
     * 0x0802AD0A, then left high). Not continuity-checked to the FPC yet.
     * The app resets the panel with SWRESET instead; see lcd_resx_hold_high().
     */
    delay_ms(120);
}

/*
 * Hold the ST7789V's RESX (PD6) high as a push-pull output.
 *
 * Stock pulses PD6 at boot and then keeps it driven high. OpenScope never
 * configured PD6, so the panel's active-low reset input was left floating;
 * a low pulse longer than ~9 us resets the panel (ST7789V datasheet, reset
 * timing) and leaves it in its power-on state: sleep in, display off, a
 * white screen while the MCU keeps running. Output data is set high before
 * the pin becomes an output, so the line never glitches low.
 */
void lcd_resx_hold_high(void)
{
    GPIOD_SCR = 1u << LCD_RESX_PIN;                                /* ODR high first */
    GPIOD_CRL = (GPIOD_CRL & ~(0xFu << (LCD_RESX_PIN * 4u)))
              | (0x3u << (LCD_RESX_PIN * 4u));                     /* push-pull, 50 MHz */
}
