/* Same emulated panel and opaque glyph path as the font regression. */
#define main run_font_suite
#include "test_font.c"
#undef main
#include "theme.h"
#include "fmt_float.h"
#define CHART_X 10
#define CHART_Y 88
#define CHART_W 300
#define CHART_H 100
#define CHART_SAMPLES 300
#define HIST_BINS 20
#define METER_TOP 18
#define METER_BOTTOM 210
#define UNIT_X 248
typedef struct { const char *unit; } meter_mode_info_t;
typedef int meter_reading_t;
static const char *display_unit(const meter_mode_info_t *m, const meter_reading_t *r,
                                uint8_t mode) { return m->unit; }
#define live_ac_dc(m,r,i) ((i) ? "AC":"DC")
#define live_symbol(m,r,i) ((i) ? "~":"")
static const theme_t theme = { .highlight=1,.ch1=0xf800,.ch2=0xffe0,
    .grid=3,.grid_center=4,.text_primary=0xffff,.text_secondary=0x5ff };
const theme_t *theme_get(void) { return &theme; }
static bool meter_screen_last_continuity_flash, meter_stats_valid;
static float meter_min_val, meter_max_val, meter_avg_accum;
static float hist_min_val, hist_max_val, chart_min, chart_max, chart_buf[300];
static unsigned hist_bins[20], hist_total, chart_head, chart_count, meter_avg_count;
static const char *history_unit;
static int history_decimals = 3;
#include "meter_paint.inc"

static void paint(int view, int i, bool full)
{
    meter_mode_info_t m = {i%2 ? "mV":"V"};
    compact_reading(&m,i%2,NULL,i%3 ? "-1.235":"OL",full);
    if (view) draw_meter_stats(&m,full);
    else draw_meter_chart(chart_buf[i%300],full);
}

int main(void)
{
    static unsigned short before[LCD_HEIGHT][LCD_WIDTH];
    for (int view=0;view<2;view++) {
        memset(fb,0,sizeof fb);
        for (int i=0;i<405;i++) {
            meter_stats_valid = i>0;
            hist_total = meter_avg_count = i;
            hist_bins[i%20]++;
            chart_buf[i%300] = (i*117%137)-68;
            chart_count = i < 300 ? i+1 : 300;
            chart_head = (i+1)%300;
            meter_min_val = chart_min = -i;
            meter_max_val = chart_max = i;
            paint(view,i,i==0);
            memcpy(before,fb,sizeof fb);
            memset(fb,0,sizeof fb);
            paint(view,i,true);
            if (memcmp(before,fb,sizeof fb)) {
                for (int y=0;y<240;y++) for (int x=0;x<320;x++)
                    if (before[y][x]!=fb[y][x]) {
                        printf("view %d frame %d x%d y%d\n",view,i,x,y);
                        return 1;
                    }
            }
        }
    }
    puts("PASS 810 Graph and Stats updates vs full panel");
}
