/* Included by the adapted i_audio.c after its channel and ring definitions. */
#pragma once
#include "audio_mix.h"

_Static_assert(DOOM_AUDIO_CHANNELS == 8 && PWM_AUDIO_SILENCE == 128,
               "check mixer headroom and output bias");
_Static_assert(AUDIO_READ_CHUNK == MIX_BLOCK, "check flash read size");

typedef struct {
    uint32_t address, bytes;
    uint8_t step, volume;
} mix_voice_t;

/* The pinned s_sound.c stores a byte length excluding the eight-byte DMX
 * header. 22,050 Hz lumps use every second byte. Keep the final odd byte
 * without reading into the following lump. Channel time advances only at
 * refill entry, never by the amount of speculative audio we generate. */
static inline unsigned mix_prepare(mix_voice_t *voices, uint32_t start_count) {
    unsigned active = 0;
    for (unsigned i = 0; i < DOOM_AUDIO_CHANNELS; ++i) {
        doom_sound_channel_t *ch = &sound_channels[i];
        if (!ch->sfx_index) continue;
        const soundLumpData_t *lump = &p_wad_immutable_flash_data->soundLumps[ch->sfx_index];
        if (!lump->lumpAddress || lump->length <= 0 || lump->increment < 0) {
            I_StopSound(i);
            continue;
        }
        unsigned step = lump->increment ? lump->increment : 1;
        unsigned length = lump->length;
        unsigned count = (length + step - 1) / step;
        uint32_t elapsed = ch->started ? start_count - ch->last_sample_count : 0;
        if (ch->offset >= count || elapsed >= count - ch->offset) {
            I_StopSound(i);
            continue;
        }
        ch->offset += elapsed;
        ch->last_sample_count = start_count;
        ch->started = 1;
        if (!ch->volume || !_g->snd_SfxVolume) continue;
        unsigned skip = ch->offset * step;
        voices[active++] = (mix_voice_t){
            (uint32_t)(uintptr_t)lump->lumpAddress + DMX_DATA_SOUND_OFFSET + skip,
            length - skip, step, ch->volume
        };
    }
    return active;
}

static inline void mix_add(int16_t *sum, unsigned count, mix_voice_t *v) {
    unsigned step = v->step;
    while (count && v->bytes) {
        unsigned n = AUDIO_READ_CHUNK / step;
        if (n > count) n = count;
        unsigned bytes = n * step;
        if (bytes > v->bytes) {
            bytes = v->bytes;
            n = (bytes + step - 1) / step;
        }
        extMemSetCurrentAddress(v->address);
        extMemGetDataFromCurrentAddress(sample_scratch, bytes);
        for (unsigned i = 0; i < n; ++i)
            sum[i] += mix_effect(sample_scratch[i * step], v->volume);
        sum += n;
        count -= n;
        v->address += bytes;
        v->bytes -= bytes;
    }
}

static inline void mix_refill(uint8_t *output, uint32_t current_count, unsigned fill_count,
                              int16_t *sum, int music, mix_stats_t *stats) {
    mix_voice_t voices[DOOM_AUDIO_CHANNELS];
    uint32_t start = current_count + DOOM_AUDIO_DELAY;
    unsigned active = mix_prepare(voices, start);
    int16_t history[2] = {0, 0};
    for (unsigned base = 0; base < fill_count; base += MIX_BLOCK) {
        unsigned count = fill_count - base;
        if (count > MIX_BLOCK) count = MIX_BLOCK;
        unsigned pos = start + base;
        for (unsigned i = 0; i < count; ++i)
            sum[i] = music ? mix_music(music_buffer[(pos + i) & AUDIO_BUFFER_MASK]) : 0;
        for (unsigned i = 0; i < active; ++i)
            mix_add(sum, count, &voices[i]);

        /* TMR6 consumes and clears each PWM slot. Publish only the final
         * value, with no transient silence or partially mixed channels. */
        for (unsigned i = 0; i < count; ++i) {
            /* Carry the two raw samples across blocks, never across refills.
             * Bypass the first two positions where no prior input exists. */
            unsigned index = (base + i) & 1u;
            int32_t shaped = base + i < 2 ? sum[i] : mix_presence(sum[i], history[index]);
            history[index] = sum[i];
            int32_t level = mix_level(shaped);
            uint8_t out = mix_output(shaped, level);
            output[(pos + i) & AUDIO_BUFFER_MASK] = out;
            if (stats) {
                unsigned amp = out < 128 ? 128 - out : out - 128;
                if (amp > stats->peak) stats->peak = amp;
                stats->abs_sum += amp;
                stats->limited += level > MIX_KNEE;
            }
        }
        if (stats) {
            /* Sample-clock ticks include music generation, flash and IRQs.
             * Check completion against the first slot of each block, a
             * conservative deadline even if playback has already begun. */
            uint32_t dt = pwm_audio_get_sample_count() - current_count;
            if (!base && dt > stats->first_max) stats->first_max = dt;
            stats->late_blocks += dt >= DOOM_AUDIO_DELAY + base;
            if (base + count == fill_count) {
                if (dt > stats->full_max) stats->full_max = dt;
                stats->total_ticks += dt;
                stats->samples += fill_count;
                ++stats->refills;
            }
        }
    }
}
