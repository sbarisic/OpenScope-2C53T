/*
 * OpenScope 2C53T — honest measurements over a raw capture record.
 * See scope_measure.h for what is computed and, more importantly, what is
 * deliberately not.
 *
 * Pure C, no hardware, no floats-in-printf: host-testable as-is, and the host
 * test (tests/test_scope_measure.c) compiles THIS file rather than a
 * transcription of it.
 */

#include "scope_measure.h"
#include "adc_rail.h"
#include "avg_sample.h"

#include <math.h>
#include <string.h>

/* Find a stable logic level in each half of a bimodal histogram.
 * Overshoot can be a substantial fraction of a short period. Taking 90%
 * of a peak can start the fall timer at the end of rising-edge ringing. */
static bool plateau(const uint16_t *hist, unsigned start, unsigned stop,
                    unsigned n, unsigned radius, uint8_t *level)
{
    unsigned total=0, below=0;
    for (unsigned i=start;i<stop;i++) total+=hist[i];
    if (total*10<n) return false;
    for (unsigned i=start;i<stop;i++) {
        below+=hist[i];
        if (2*below<total) continue;
        unsigned count=0;
        for (unsigned j=i>start+radius?i-radius:start;j<=i+radius && j<stop;j++)
            count+=hist[j];
        *level=(uint8_t)i;
        return count*5>=total*3;
    }
    return false;
}

static void levels(const uint8_t *samples, uint16_t n, scope_measure_t *out,
                   uint8_t *edge_levels)
{
    if (out == NULL)
        return;

    memset(out, 0, sizeof(*out));

    if (samples == NULL || n < 2)
        return;                     /* out->valid stays false */

    /* ── Pass 1: extrema and the two integer accumulators ──────────────
     *
     * 65535 * 255^2 = 4,261,413,375 < UINT32_MAX. Keep the
     * variance products below in double to avoid cancellation. */
    uint8_t  smin = samples[0];
    uint8_t  smax = samples[0];
    uint32_t sum = 0;
    uint32_t sum_sq = 0;
    uint16_t hist[256];
    memset(hist, 0, sizeof(hist));

    for (uint16_t i = 0; i < n; i++) {
        uint8_t s = samples[i];
        if (s < smin) smin = s;
        if (s > smax) smax = s;
        sum    += s;
        sum_sq += (uint32_t)s * s;
        hist[s]++;
    }

    out->valid = true;
    out->min   = smin;
    out->max   = smax;
    out->pp    = (uint8_t)(smax - smin);
    out->clipped = adc_on_rail(smin) || adc_on_rail(smax);
    out->mean  = (float)sum / (float)n;

    /* Trimmed extremes, filled by the robust-pp walk below and reused by the
     * rise/fall edge references in pass 4. Default to the raw extremes so they
     * are always defined. */
    uint8_t rob_lo = smin, rob_hi = smax;

    /* Robust peak-to-peak: walk the histogram in from both ends until 0.5%
     * of the samples (n/200, at least 1) have been discarded on each side,
     * then take the span of what remains. See the header for why: raw
     * max-min is inflated by the noise tails, measured at +4..+10% of a
     * commanded amplitude in EXP-19. O(256), no second pass over samples. */
    {
        uint16_t trim = (uint16_t)(n / 200u);
        if (trim == 0u) trim = 1u;

        uint16_t lo = smin, hi = smax;
        uint32_t acc = 0;
        while (lo < hi && acc + hist[lo] <= trim) { acc += hist[lo]; lo++; }
        acc = 0;
        while (hi > lo && acc + hist[hi] <= trim) { acc += hist[hi]; hi--; }
        out->pp_robust = (uint8_t)(hi - lo);
        rob_lo = (uint8_t)lo;
        rob_hi = (uint8_t)hi;
    }
    out->lo_robust = rob_lo;
    out->hi_robust = rob_hi;

    /* Variance about the mean, computed as E[x^2] - E[x]^2 in integer form
     * (n*sum_sq - sum^2) / n^2 so the subtraction happens before any
     * rounding. Clamped at 0 against a -0.0 from a perfectly flat record. */
    {
        double num = (double)n * (double)sum_sq - (double)sum * (double)sum;
        double var = num / ((double)n * (double)n);
        if (var < 0.0) var = 0.0;
        out->ac_rms = sqrtf((float)var);
    }

    /* The gate uses the ROBUST span. Raw max-min lets one stray sample open
     * it: an idle CH2 (noise +-1 count) reached pp 6 in 2 records of 40 on a
     * single spike, and the strip then printed Duty 0.1% and 88%. Its
     * pp_robust stayed 2 in all 40, and no real signal in the fixtures has
     * pp_robust below 10. */
    out->level_valid = (out->pp_robust >= SCOPE_MEASURE_MIN_PP);
    if (edge_levels && out->level_valid) {
        unsigned split=(rob_hi+rob_lo+1)/2;
        unsigned radius=(out->pp_robust+15u)/16u;
        uint8_t low,high;
        if (plateau(hist,smin,split,n,radius,&low) &&
            plateau(hist,split,smax+1u,n,radius,&high) &&
            (high-low)*5>=2*out->pp_robust) {
            edge_levels[0]=low;
            edge_levels[1]=high;
        } else {
            edge_levels[0]=rob_lo;
            edge_levels[1]=rob_hi;
        }
    }
}

void scope_measure_levels(const uint8_t *samples, uint16_t n, scope_measure_t *out)
{
    levels(samples,n,out,NULL);
}

void scope_measure_record(const uint8_t *samples, uint16_t n, scope_measure_t *out)
{
    uint8_t edge_levels[2];
    levels(samples,n,out,edge_levels);
    if (!out || !out->level_valid)
        return;                     /* duty/cycles would be counting noise */

    const uint8_t smin = out->min, smax = out->max;
    const uint8_t rob_lo = edge_levels[0], rob_hi = edge_levels[1];
    /* ── Pass 2: duty cycle ────────────────────────────────────────────
     *
     * Fraction of the record spent above the mid-level, mid = (min+max)/2.
     * Both the threshold and the comparison are order-preserving under any
     * affine counts->volts mapping, so this number is already correct in the
     * calibrated world — it does not need the calibration to exist.
     *
     * The mid-level is computed in halves (mid2 = min+max, compared against
     * 2*s) so no rounding is introduced for odd min+max. */
    {
        uint16_t mid2 = (uint16_t)smin + (uint16_t)smax;
        uint32_t above = 0;
        for (uint16_t i = 0; i < n; i++) {
            if ((uint16_t)(2u * (uint16_t)samples[i]) > mid2)
                above++;
        }
        out->duty_pct = (float)above * 100.0f / (float)n;
    }

    /* ── Pass 3: cycles within the record ──────────────────────────────
     *
     * Count low->high transitions of a Schmitt trigger centred on the
     * mid-level, with hysteresis of pp/8 (>= 1 count) so a noisy trace does
     * not chatter across the threshold. Each such transition is one full
     * cycle of whatever is on screen.
     *
     * This is a COUNT, not a frequency. Turning it into Hz needs the sample
     * rate; when a timebase exists, frequency = cycles * rate / n and this
     * field is what to multiply. */
    {
        uint16_t mid2  = (uint16_t)smin + (uint16_t)smax;
        uint16_t hyst2 = (uint16_t)(out->pp / 4u);   /* 2 * (pp/8)          */
        if (hyst2 < 2u) hyst2 = 2u;                  /* 2 * 1 count minimum */

        uint16_t hi_thr2 = (uint16_t)(mid2 + hyst2);
        uint16_t lo_thr2 = (mid2 > hyst2) ? (uint16_t)(mid2 - hyst2) : 0u;

        int state = 0;              /* 0 = below/unknown, 1 = above */
        uint16_t rising = 0;
        uint16_t first_rise = 0, last_rise = 0;   /* integer, for duty span   */
        float    pc_first = 0.0f, pc_last = 0.0f; /* interpolated crossings   */
        uint16_t pc_count = 0;                    /* genuine crossings only   */
        uint16_t prev_s2 = (uint16_t)(2u * (uint16_t)samples[0]);

        for (uint16_t i = 0; i < n; i++) {
            uint16_t s2 = (uint16_t)(2u * (uint16_t)samples[i]);
            if (state == 0) {
                if (s2 >= hi_thr2) {
                    state = 1;
                    if (rising == 0) first_rise = i;
                    last_rise = i;
                    rising++;

                    /* Sub-sample crossing (issue #26). The integer index i is
                     * the first sample AT OR ABOVE hi_thr2 — rounded up to the
                     * sample after the true crossing. That sub-sample bias is
                     * the same on the first and last edge only on AVERAGE; with
                     * few periods in the window it does not cancel, the span
                     * reads short, and the period reads low (Stlkv measured
                     * -0.4% at ~40 periods worsening to -5% at ~6, #18). Locate
                     * where the signal actually crossed hi_thr2 between i-1 and
                     * i and use that fractional index for the span instead.
                     *
                     * A rise at i == 0 is the record starting mid-high-phase,
                     * not a threshold crossing: it still counts as a cycle
                     * (rising++ above) but it must NOT anchor the period, or its
                     * integer index would be mixed with interpolated ones and
                     * reintroduce a whole-sample error. Every rise at i > 0 is a
                     * genuine crossing (the previous sample was below hi_thr2). */
                    if (i > 0u && s2 > prev_s2) {
                        float frac = (float)((int)hi_thr2 - (int)prev_s2) /
                                     (float)((int)s2 - (int)prev_s2);
                        float cross = (float)(i - 1u) + frac;
                        if (pc_count == 0u) pc_first = cross;
                        pc_last = cross;
                        pc_count++;
                    }
                }
            } else {
                if (s2 <= lo_thr2)
                    state = 0;
            }
            prev_s2 = s2;
        }

        /* One crossing only tells you where the record happened to start
         * relative to the waveform. A period is the interval BETWEEN
         * crossings, so two are the minimum for any cycle statement. */
        out->cycles = rising;
        out->cycles_valid = (rising >= 2u);

        if (out->cycles_valid) {
            /* Period measured the accurate way: the span from the first to
             * the last rising crossing, divided by the number of whole
             * periods in that span. Units are SAMPLES — the only horizontal
             * unit this instrument can honestly quote. Multiply by the
             * sample interval to get seconds the day a timebase exists;
             * that one multiplication is the entire wiring job. */
            if (pc_count >= 2u) {
                out->period_samples = (pc_last - pc_first) /
                                      (float)(pc_count - 1u);
            } else {
                /* Fewer than two genuine crossings (e.g. a record that starts
                 * high and holds one clean cycle) — fall back to the integer
                 * span, which is all the information present. */
                out->period_samples = (float)(last_rise - first_rise) /
                                      (float)(rising - 1u);
            }
            out->period_valid = (out->period_samples > 0.0f);

            /* ── Duty, recomputed over WHOLE CYCLES ────────────────────
             *
             * BENCH 2026-08-14. Pass 2 measures duty across the entire
             * record, which is only unbiased when the record holds an
             * integer number of cycles. It does not: a 2 Hz square at the
             * current acquisition rate gives ~600 samples/cycle in a 1024
             * sample buffer = ~1.7 cycles, so the leftover 0.7 cycle drags
             * the answer around with the window phase. Measured on a
             * commanded 24.7% square, the badge wandered across roughly
             * 20-40% — and the predicted phase-bias range for that record
             * is 14-29%, which matches.
             *
             * [first_rise, last_rise) spans exactly (rising-1) whole
             * cycles by construction, so duty over that span is
             * phase-independent. Still affine-invariant, so it remains
             * correct before any calibration exists.
             *
             * NOTE this does not explain readings near 50% on that signal,
             * which phase bias alone cannot produce. That, and the cycle
             * detector intermittently finding nothing, point at the record
             * not being a uniform-rate time series — the open timebase
             * question (dev plan F4), not an arithmetic problem here. */
            uint32_t above_c = 0;
            for (uint16_t i = first_rise; i < last_rise; i++) {
                if ((uint16_t)(2u * (uint16_t)samples[i]) > mid2)
                    above_c++;
            }
            uint16_t span = (uint16_t)(last_rise - first_rise);
            if (span > 0u)
                out->duty_pct = (float)above_c * 100.0f / (float)span;
        }
    }

    /* ── Pass 4: edge rise / fall time, in SAMPLES ─────────────────────
     *
     * 10%->90% on the first clean rising edge, 90%->10% on the first clean
     * falling edge. This retires src/tasks/measurement.c: rise/fall time was
     * the only quantity that engine computed which this module did not, and it
     * did it in fabricated volts-and-seconds (a hardcoded 3.3/32768 scale and a
     * caller-supplied sample_rate this board does not have). Here it is in the
     * unit the instrument actually observes.
     *
     * The 10/90 references use stable plateaus or the trimmed span, not the
     * raw extremes, so a handful of noise-tail samples cannot stretch the
     * levels and shorten every edge — the same reasoning as pp_robust. Each
     * crossing is linearly interpolated between its bracketing samples;
     * (level - prev) / (cur - prev) is correct for both directions of travel.
     * Only the first edge of each kind is reported: with an unknown, possibly
     * sub-cycle window, averaging edges of different quality would be a worse
     * number than one clean one. */
    {
        float lo = (float)rob_lo, hi = (float)rob_hi;
        float amp = hi - lo;
        if (amp >= 1.0f) {
            float l10 = lo + 0.10f * amp;
            float l90 = lo + 0.90f * amp;
            float rise_start = -1.0f, rise_end = -1.0f;
            float fall_start = -1.0f, fall_end = -1.0f;

            for (uint16_t i = 1; i < n; i++) {
                float prev = (float)samples[i - 1];
                float cur  = (float)samples[i];

                /* Restart an unfinished crossing if the signal returned to
                 * its starting side before reaching the other threshold. */
                if (rise_end < 0.0f && prev < l10 && cur >= l10)
                    rise_start = (float)(i - 1u) + (l10 - prev) / (cur - prev);
                if (rise_start >= 0.0f && rise_end < 0.0f &&
                    prev < l90 && cur >= l90)
                    rise_end = (float)(i - 1u) + (l90 - prev) / (cur - prev);

                if (fall_end < 0.0f && prev > l90 && cur <= l90)
                    fall_start = (float)(i - 1u) + (l90 - prev) / (cur - prev);
                if (fall_start >= 0.0f && fall_end < 0.0f &&
                    prev > l10 && cur <= l10)
                    fall_end = (float)(i - 1u) + (l10 - prev) / (cur - prev);
                if (rise_end>=0.0f && fall_end>=0.0f) break;
            }

            if (rise_start >= 0.0f && rise_end >= rise_start) {
                out->rise_samples = rise_end - rise_start;
                out->rise_valid   = true;
            }
            if (fall_start >= 0.0f && fall_end >= fall_start) {
                out->fall_samples = fall_end - fall_start;
                out->fall_valid   = true;
            }
        }
    }
}

void scope_measure_refine(const uint8_t *samples, const int8_t *frac, uint16_t n,
                          scope_measure_t *out)
{
    if (samples == NULL || frac == NULL || out == NULL || !out->valid || n < 2)
        return;
    int64_t sum = 0;
    uint64_t sum_sq = 0;
    int32_t lo = INT32_MAX, hi = INT32_MIN;
    for (uint16_t i = 0; i < n; i++) {
        const int32_t v = avg_fine(samples, frac, i);       /* below 2^16 */
        sum    += v;
        sum_sq += (uint64_t)((int64_t)v * v);
        if (samples[i] >= out->lo_robust && v < lo) lo = v;
        if (samples[i] <= out->hi_robust && v > hi) hi = v;
    }
    out->mean = (float)sum / ((float)n * 256.0f);
    double var = ((double)n * (double)sum_sq - (double)sum * (double)sum) / ((double)n * (double)n);
    if (var < 0.0) var = 0.0;
    out->ac_rms  = sqrtf((float)var) / 256.0f;
    out->lo_fine = (float)lo / 256.0f;
    out->hi_fine = (float)hi / 256.0f;
    out->fine    = true;
}

/* ── Software display trigger ──────────────────────────────────────────
 *
 * See the header for the contract. The arm/fire split is what makes this a
 * trigger rather than a bare comparator: on a noisy signal a plain "first
 * sample >= threshold" fires on the first stray sample, and the phase it
 * returns walks with the noise. Requiring the signal to first sit `hyst`
 * counts on the far side means it fires on the genuine edge, once per cycle,
 * at the same phase every frame — which is the whole point of triggering.
 */
int scope_measure_find_trigger(const uint8_t *buf, uint16_t max_start,
                               uint8_t threshold, bool rising, uint8_t hyst)
{
    if (buf == NULL)
        return -1;

    int thr = (int)threshold;
    int lo  = thr - (int)hyst; if (lo < 0)   lo = 0;
    int hi  = thr + (int)hyst; if (hi > 255) hi = 255;

    bool armed = false;
    for (uint32_t i = 0; i <= (uint32_t)max_start; i++) {
        int s = (int)buf[i];
        if (rising) {
            if (!armed) {
                if (s <= lo) armed = true;
            } else if (s >= thr) {
                return (int)i;
            }
        } else {
            if (!armed) {
                if (s >= hi) armed = true;
            } else if (s <= thr) {
                return (int)i;
            }
        }
    }
    return -1;
}
