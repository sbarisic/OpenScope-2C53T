#pragma once
#include <stdint.h>

/* Q4 output units. Give music 3 dB more than effects before applying
 * the common 15 dB gain. 2893 + 8 * 2032 = 19149 fits in int16_t.
 * The following EQ and gain use int32_t. Round both signs alike. */
enum { MIX_BLOCK = 512, MIX_KNEE = 48 * 16, MIX_SPAN = 127 * 16 - MIX_KNEE };

static inline int32_t mix_music(int32_t sample) {
    int32_t value = sample * 5786;  /* +3 dB in Q12, then convert Q8 to Q4 */
    return (value + 32768 - (value < 0)) >> 16;
}

static inline int32_t mix_effect(uint8_t sample, int volume) {
    int32_t value = ((int32_t)sample - 128) * volume;
    return (value + 4 - (value < 0)) >> 3;
}

/* Two samples at 11025 Hz give opposite phase near the 2700 Hz continuity
 * tone. H(z) = 1 + (13/64)(1 - z^-2) peaks at 2756 Hz (+2.96 dB)
 * and leaves DC and Nyquist at unity. The 40% duty buzzer sweep peaked
 * near 2750 Hz on one phone recording. It is not a calibrated PWM response.
 * Limit the history to this refill because future PWM slots are revisited. */
static inline int32_t mix_presence(int32_t sample, int32_t previous) {
    int32_t delta = (sample - previous) * 13;
    return sample + ((delta + 32 - (delta < 0)) >> 6);
}

static inline int32_t mix_level(int32_t sum) {
    /* +9 dB on top of the original +6 dB, rounded once in Q12.
     * The EQ raises the worst-case sum to 26928. Its scaled product
     * and the soft saturation numerator both fit signed 32-bit math. */
    const int32_t gain = 23034;
    return ((sum < 0 ? -sum : sum) * gain + 2048) >> 12;
}

/* Below the knee, lift the combined signal up to 4/3 (+2.50 dB).
 * Adjacent refills revisit future slots, so the gain depends only on
 * this magnitude. There is no release time after a loud effect.
 * Input is Q4, output is a rounded whole count from PWM silence. */
static inline int32_t mix_quiet_magnitude(uint32_t level) {
    if (level <= 16u * 16u) return (level + 6u) / 12u;

    /* u falls from 1 to 0 over 32 counts (512 Q4 steps). The extra
     * gain u^2*(3-2u)/3 has zero derivative at both joins. The weight
     * fits in Q27. Only level*weight needs a wide multiply. Truncating
     * its fractional part is exact for the final integer division. */
    _Static_assert(MIX_KNEE - 16 * 16 == 512, "check smoothstep scale");
    uint32_t u = MIX_KNEE - level;
    uint32_t weight = u * u * (3u * 512u - 2u * u);
    uint32_t extra = (uint32_t)(((uint64_t)level * weight) >> 27);
    return (3u * level + extra + 24u) / 48u;
}

/* Above 48 counts, x counts of excess contribute 79*x/(79+x).
 * The slope starts at one and tends to zero as magnitude approaches 127. */
static inline uint8_t mix_output(int32_t sum, int32_t level) {
    int32_t magnitude;
    if (level > MIX_KNEE) {
        int32_t x = level - MIX_KNEE;
        level = MIX_KNEE + (MIX_SPAN * x + (MIX_SPAN + x)/2) / (MIX_SPAN + x);
        magnitude = (level + 8) >> 4;
    } else {
        magnitude = mix_quiet_magnitude((uint32_t)level);
    }
    return (uint8_t)(128 + (sum < 0 ? -magnitude : magnitude));
}

typedef struct {
    uint32_t refills, first_max, full_max, total_ticks, late_blocks;
    uint32_t samples, limited, peak, abs_sum, music_clips, music_samples;
} mix_stats_t;

mix_stats_t *game_mix_stats(void);
