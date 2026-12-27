/* Replay the pre-update 30 s means through the instrument's runtime fit.
 * The final battery-only reference in each run supplies the ADC cutoff.
 * This replay cannot recover the individual one-second ADC windows. */
#include <stdio.h>
#include "battery_runtime.h"

int main(void)
{
    static const unsigned refs[] = {1510, 1511, 1512};
    static const unsigned lengths[] = {22, 38, 37};
    char line[128];
    unsigned total = 0;
    double rate = 0;
    if (!fgets(line, sizeof line, stdin)) return 1;
    for (unsigned run = 0; run < 3; ++run) {
        uint16_t samples[RUN_HISTORY];
        unsigned n = lengths[run];
        double sum = 0, xx = 0;
        for (unsigned i = 0; i < n; ++i) {
            unsigned id, mv, seconds;
            double minute;
            if (!fgets(line, sizeof line, stdin) ||
                sscanf(line, "%u,%lf,%u,%u", &id, &minute, &mv, &seconds) != 4 ||
                id != run+1 || seconds != RUN_INTERVAL || minute != total/2.0 ||
                mv < 2500 || mv > 6000) return 1;
            samples[i] = mv;
            double x = (2.0*i - (n-1)) * seconds / 7200.0;
            sum += x * mv;
            xx += x * x;
            ++total;
        }
        unsigned cutoff = battery_ratio(BAT_LOW_COUNT, refs[run]);
        battery_runtime_t r = runtime_fit(samples, n, cutoff);
        if (!r.minutes) return 1;
        printf("Run %u: %u samples, %.1f mV/h, %u mAh, %u mA, %u min remaining\n",
               run+1, n, sum/xx, r.usable_mah, r.estimated_ma, r.minutes);
        if (run > 0) rate += r.estimated_ma / 2.0;
        if (run == 2)
            printf("Runs 2 and 3 mean: %.1f mA, projected total %.2f h\n",
                   rate, total*RUN_INTERVAL/3600.0 + r.usable_mah/rate);
    }
    return fgets(line, sizeof line, stdin) || ferror(stdin);
}
