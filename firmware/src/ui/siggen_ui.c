/*
 * OpenScope 2C53T - Signal Generator UI
 */

#include "ui.h"
#include "lcd.h"
#include "font.h"
#include "theme.h"
#include "signal_gen.h"
#ifdef AWG
#include "awg_ui.h"
#include "softkey.h"
#include <stddef.h>
#endif

/* Helper: format a float as "X.X" into buf, returns length written */
static int fmt_float1(char *buf, float val)
{
    int i = 0;
    int whole = (int)val;
    int frac = (int)((val - (float)whole) * 10.0f + 0.5f);
    if (frac >= 10) { whole++; frac = 0; }
    if (whole >= 10) buf[i++] = (char)('0' + whole / 10);
    buf[i++] = (char)('0' + whole % 10);
    buf[i++] = '.';
    buf[i++] = (char)('0' + frac);
    return i;
}

/* Draw the signal generator screen: rows 16-223. The bottom bar is
 * draw_siggen_hints(). */
void draw_siggen_screen(uint32_t frame)
{
    (void)frame;
#ifdef AWG
    if (aw_visible() && !gen_fsk_active()) {aw_draw();return;}
#endif
    const theme_t *th = theme_get();
#ifndef AWG
    lcd_fill_rect(0, 16, LCD_WIDTH, LCD_HEIGHT - 32, th->background);
#endif

    const siggen_config_t *cfg = siggen_get_config();

#if defined(RESIDENT) && defined(CH1_STREAM) && !defined(SDR_GUEST)
    if (gen_fsk_active()) {
#ifdef AWG
        aw_invalidate();
        lcd_fill_rect(0,16,LCD_WIDTH,LCD_HEIGHT-16,th->background);
#endif
        font_draw_string_box(0, 82, LCD_WIDTH, "FSK TX", th->highlight,
                             th->background, &font_small, FONT_ALIGN_CENTER);
        font_draw_string_box(0, 115, LCD_WIDTH, "Press any key to stop", th->ch1,
                             th->background, &font_small, FONT_ALIGN_CENTER);
        draw_gen_sign();
        return;
    }
#endif
#ifndef AWG
    /* Waveform preview: generate samples and plot */
    static int16_t preview_buf[280];
    float preview_rate = cfg->frequency_hz * 280.0f / 2.5f;
    if (preview_rate < 1.0f) preview_rate = 1.0f;

    siggen_fill_buffer(preview_buf, 280, preview_rate);

    uint16_t y_center = 75;
    for (uint16_t x = 0; x < 280; x++) {
        int16_t y_off = (int16_t)(((int32_t)preview_buf[x] * 30) / 32767);
        uint16_t py = (uint16_t)(y_center - y_off);
        if (py >= 18 && py < LCD_HEIGHT - 16) {
            lcd_set_pixel(x + 20, py, th->ch1);
            if (py + 1 < LCD_HEIGHT - 16)
                lcd_set_pixel(x + 20, py + 1, th->ch1);
        }
    }

    uint16_t param_y = 112;
    uint16_t label_x = 20;
    uint16_t value_x = 120;
#endif

    /* Waveform name */
    static const char *wave_names[] = {
        "Sine", "Square", "Triangle", "Sawtooth",
        "FullRect", "HalfRect", "Pulse", "Noise"
    };
    const char *wname = (cfg->waveform < SIGGEN_WAVEFORM_COUNT)
                        ? wave_names[cfg->waveform] : "?";

#ifndef AWG
    font_draw_string(label_x, param_y, "Waveform",
                     th->text_secondary, th->background, &font_small);
    font_draw_string(value_x, param_y, wname,
                     th->text_primary, th->background, &font_medium);
#endif

    /* Frequency */
    char freq_str[16];
    int i = 0;
    float f = cfg->frequency_hz;
    if (f >= 1000.0f) {
        int fk = (int)(f / 1000.0f);
        int fd = ((int)f % 1000) / 100;
        if (fk >= 10) freq_str[i++] = (char)('0' + fk / 10);
        freq_str[i++] = (char)('0' + fk % 10);
        freq_str[i++] = '.';
        freq_str[i++] = (char)('0' + fd);
        freq_str[i++] = ' ';
        freq_str[i++] = 'k'; freq_str[i++] = 'H'; freq_str[i++] = 'z';
    } else {
        int fi = (int)f;
        if (fi >= 100) freq_str[i++] = (char)('0' + fi / 100);
        if (fi >= 10) freq_str[i++] = (char)('0' + (fi / 10) % 10);
        freq_str[i++] = (char)('0' + fi % 10);
        freq_str[i++] = ' ';
        freq_str[i++] = 'H'; freq_str[i++] = 'z';
    }
    freq_str[i] = '\0';

#ifndef AWG
    font_draw_string(label_x, param_y + 22, "Frequency",
                     th->text_secondary, th->background, &font_small);
    font_draw_string(value_x, param_y + 20, freq_str,
                     th->text_primary, th->background, &font_medium);
#endif

    /* Amplitude -- now dynamic */
    char amp_str[16];
    i = fmt_float1(amp_str, cfg->amplitude_vpp);
    amp_str[i++] = ' '; amp_str[i++] = 'V';
    amp_str[i++] = 'p'; amp_str[i++] = 'p';
    amp_str[i] = '\0';

#ifndef AWG
    font_draw_string(label_x, param_y + 44, "Amplitude",
                     th->text_secondary, th->background, &font_small);
    font_draw_string(value_x, param_y + 42, amp_str,
                     th->text_primary, th->background, &font_medium);
#endif

    /* Duty applies only to square and pulse. */
    bool duty=cfg->waveform==SIGGEN_SQUARE || cfg->waveform==SIGGEN_PULSE;
    char duty_str[8];
    int d=cfg->duty_cycle_pct;
    i=0;
    if (d>=10) duty_str[i++]=(char)('0'+d/10);
    duty_str[i++]=(char)('0'+d%10);
    duty_str[i++]='%';
    duty_str[i]=0;
#ifdef AWG
    const char *labels[]={"Waveform","Frequency","Amplitude",duty?"Duty":"Offset","Output"};
    const char *values[]={wname,freq_str,amp_str,duty?duty_str:"0.0 V",cfg->output_enabled?"ON":"OFF"};
    aw_draw_basic(labels,values,duty?"U/D Amp   L/R Duty   OK On/Off":"Up / Down Amplitude    OK On/Off");
#else
    font_draw_string(label_x, param_y + 66, duty?"Duty":"Offset",
                     th->text_secondary, th->background, &font_small);
    font_draw_string(value_x, param_y + 64, duty?duty_str:"0.0 V",
                     th->text_primary, th->background, &font_medium);
    /* Output state - prominent */
    if (cfg->output_enabled) {
        font_draw_string(value_x, param_y + 86, "OUTPUT ON",
                         th->success, th->background, &font_large);
    } else {
        font_draw_string(value_x, param_y + 86, "OUTPUT OFF",
                         th->warning, th->background, &font_large);
    }
    draw_gen_sign();
#endif
}

/* The keys, in the bottom bar. What they set is on the panel above. */
void draw_siggen_hints(void)
{
#ifdef AWG
    if (aw_visible()) {aw_hints();return;}
    const char *labels[]={"Move","Select",NULL,"PRM"};
    const char *values[]={siggen_get_config()->output_enabled?"Stop+AWG":"AWG","Wave",NULL,"Freq"};
    softkey_draw_values(labels,values);
#else
    const theme_t *th = theme_get();
    font_draw_string(4, LCD_HEIGHT - 14,
                     "SELECT:Wave  PRM:Freq  U/D:Amp  L/R:Duty  OK:On/Off",
                     th->text_secondary, th->status_bar_bg, &font_small);
#endif
}
