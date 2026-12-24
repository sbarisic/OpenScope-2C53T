/* Host-only scalar fixtures. No game assets, audio device or RTOS required. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "audio_mix.h"
#include "pwm_audio.h"

#define ENABLE_MUSIC 1
#define NUMSFX 9
#define LO_INFO 0
static void lprintf(int level, const char *fmt, ...) { (void)level; (void)fmt; }
enum { mus_None, NUMMUSIC = 2 };
typedef struct {
    const void *lumpAddress;
    int32_t length : 28;
    int32_t increment : 3;
} soundLumpData_t;
static soundLumpData_t lumps[NUMSFX];
static struct { soundLumpData_t *soundLumps; int musicAddrs, instruments; }
    wad = {lumps, 1, 1}, *p_wad_immutable_flash_data = &wad;
static struct { int mus_playing, snd_MusicVolume, snd_SfxVolume; }
    globals = {1, 15, 15}, *_g = &globals;
static uint8_t ring[PWM_AUDIO_BUFFER_SIZE], flash[NUMSFX][8192];
static uint32_t now, address, reads, delay;
static int32_t fixture;
static mix_stats_t stats;
static int measure;
mix_stats_t *game_mix_stats(void) { return measure ? &stats : NULL; }
uint8_t *pwm_audio_get_buffer(void) { return ring; }
uint32_t pwm_audio_get_sample_count(void) { return now; }
uint16_t pwm_audio_get_position(void) { return now % PWM_AUDIO_BUFFER_SIZE; }
void pwm_audio_start(uint32_t rate) { assert(rate == 11025); }
static void game_audio(uint32_t samples) { assert(samples == now); }
static void extMemSetCurrentAddress(uint32_t a) { address = a; }
static void extMemGetDataFromCurrentAddress(void *dest, unsigned n) {
    unsigned id = address / 8192, offset = address % 8192;
    assert(id && id < NUMSFX && offset >= 8 && n && n <= 512);
    assert(offset + n <= 8u + lumps[id].length);
    memcpy(dest, flash[id] + offset, n);
    ++reads;
    now += delay;
}
static void generateMusicOutput(int32_t *p, unsigned n) {
    assert(n && n <= 256);
    while (n--) *p++ = fixture;
}
static void OPL2_Reset(unsigned rate) { (void)rate; }
static void OPL_InitRegisters(void) {}
static void initMusic(void) {}
static void setMusic(int id) { (void)id; }
static void I_OPL_SetMusicVolume(int v) { (void)v; }
#include "i_audio.c"

static int output(int x) { return mix_output(x, mix_level(x)); }
static void start(unsigned id, int length, int step, int value) {
    lumps[id] = (soundLumpData_t){(const void *)(uintptr_t)(8192 * id), length, step};
    memset(flash[id] + 8, value, length);
    assert(I_StartSound(id, id - 1, 127, 0) == (int)id - 1);
}
/* Independent reference for the lift and soft saturation, including
 * rounding to Q4 and then to a whole PWM count above the knee. */
static int expected_magnitude(int level) {
    double x = level / 16.0;
    if (x >= 48) {
        int q4 = (int)(16 * 79 * (x - 48) / (79 + x - 48) + 0.5);
        return 48 + (q4 + 8) / 16;
    }
    if (x <= 16) return (int)(x * 4 / 3 + 0.5);
    double t = (x - 16) / 32;
    return (int)(x * (1 + (1 - 3*t*t + 2*t*t*t)/3) + 0.5);
}
static void arithmetic(void) {
    assert(output(0) == 128);
    assert(mix_music(-32768) == -2893 && mix_music(32767) == 2893);
    assert(mix_effect(0,127) == -2032 && mix_effect(255,127) == 2016);
    assert(mix_presence(512,512) == 512);
    assert(mix_presence(512,-512) == 720 && mix_presence(-512,512) == -720);
    for (int x = 1; x <= mix_presence(19149,-19149); ++x) {
        assert(output(x) >= output(x-1));
        assert(output(x) + output(-x) == 256);
    }
    int last = 0;
    for (int level = 0; level <= mix_level(mix_presence(19149,-19149)); ++level) {
        int want = expected_magnitude(level);
        assert(want >= last && want <= 127);
        assert(mix_output(1,level) == 128 + want);
        assert(mix_output(-1,level) == 128 - want);
        last = want;
    }
    const int curve[] = {0, 21, 37, 48, 61, 71, 78};
    for (unsigned i = 0; i < sizeof curve / sizeof *curve; ++i)
        assert(mix_output(1, i*16*16) == 128 + curve[i]);
    assert(mix_level(4096) == 23034);
    assert(output(16*16) == 203 && output(mix_music(16*256)) == 216);
}
static void overlap(void) {
    I_InitSound();
    /* Compare the pinned per-channel clamp to summing before the knee.
     * Eight equal and opposite contributions should cancel in any order. */
    int legacy = 128, clips = 0;
    for (int i = 1; i <= 8; ++i) {
        int value = i <= 4 ? 255 : 1;
        start(i, 3000, 1, value);
        legacy += ((value - 128) * 127) >> 7;
        if (legacy < 0 || legacy > 255) ++clips;
        legacy = legacy < 0 ? 0 : legacy > 255 ? 255 : legacy;
    }
    assert(legacy == 0 && clips == 5);
    updateSound();
    assert(reads == 32);
    for (int i = 0; i < 2048; ++i) assert(ring[i] == 128);
    for (int i = 1; i <= 8; ++i) start(i, 3000, 1, i % 2 ? 1 : 255);
    updateSound();
    assert(ring[128] == 128 && ring[2046] == 128);
    for (int sign = -1; sign <= 1; sign += 2) {
        for (int i = 1; i <= 8; ++i) start(i, 3000, 1, sign > 0 ? 255 : 0);
        for (int i = 0; i < 2048; ++i) music_buffer[i] = sign > 0 ? 32767 : -32768;
        updateSound();
        int expected = output(sign * 2893 + 8 * (sign > 0 ? 2016 : -2032));
        for (int i = 128; i < 2047; ++i) assert(ring[i] == expected);
    }
}
static void offsets(void) {
    I_InitSound();
    now = UINT32_MAX - 128;
    _g->snd_MusicVolume = 0;
    start(1, 3001, 2, 0);
    for (int i = 0; i < 1501; ++i) flash[1][8+2*i] = (uint8_t)i;
    memset(ring, 42, sizeof ring);
    updateSound();
    for (int i = 0; i < 2048; ++i) {
        int x = i < 1501 ? mix_effect((uint8_t)i,127) : 0;
        int prev = i < 1503 ? mix_effect((uint8_t)(i-2),127) : 0;
        int want = i >= 1919 ? 42 : output(i < 2 ? x : mix_presence(x,prev));
        assert(ring[(i-1)&2047] == want);
    }
    updateSound();
    assert(sound_channels[0].offset == 0);
    now += 317;
    updateSound();
    assert(sound_channels[0].offset == 317 && ring[316] == output(mix_effect(61,127)));
    now += 1184;
    updateSound();
    assert(!sound_channels[0].sfx_index);
    start(1, 2000, -1, 0);
    updateSound();
    assert(!sound_channels[0].sfx_index);
}
static void recovery(void) {
    uint8_t background[PWM_AUDIO_BUFFER_SIZE], combined[PWM_AUDIO_BUFFER_SIZE];
    I_InitSound();
    now = 1408; /* start at 1536, so the first block ends at ring wrap */
    _g->snd_MusicVolume = _g->snd_SfxVolume = 8;
    fixture = 1024;
    for (unsigned i = 0; i < PWM_AUDIO_BUFFER_SIZE; ++i) music_buffer[i] = fixture;
    updateSound();
    memcpy(background, ring, sizeof ring);
    assert(background[0] > 128);
    start(1, 1024, 1, 128);
    memset(flash[1] + 8 + 508, 255, 7);
    memset(flash[1] + 8 + 1022, 0, 2);
    updateSound();
    assert(ring[0] > background[0] && ring[510] < background[510]);
    /* Each burst can affect just two more positions via the FIR. */
    for (unsigned i = 0; i < 1919; ++i) {
        if ((i >= 508 && i < 517) || (i >= 1022 && i < 1026)) continue;
        unsigned pos = (1536 + i) & AUDIO_BUFFER_MASK;
        assert(ring[pos] == background[pos]);
    }
    memcpy(combined, ring, sizeof ring);
    updateSound();
    assert(!memcmp(combined, ring, sizeof ring));
    now += 300;
    updateSound();
    for (unsigned i = 302; i < 1919; ++i) {
        unsigned pos = (1536 + i) & AUDIO_BUFFER_MASK;
        assert(ring[pos] == combined[pos]);
    }
}
static void controls(void) {
    I_InitSound();
    _g->snd_MusicVolume = _g->snd_SfxVolume = 15;
    now = 0;
    fixture = 8192;
    start(1, 6000, 1, 144);
    updateSound();
    now = 1024;
    updateSound();
    int music = mix_music(fixture);
    assert(ring[0] == output(mix_presence(music + 254,254)));
    assert(ring[2] == output(music + 254));
    unsigned before = reads;
    _g->snd_SfxVolume = 0;
    updateSound();
    assert(reads == before && ring[0] == output(mix_presence(music,0)));
    I_PauseSong(1);
    updateSound();
    assert(ring[0] == 128);
    now += 16;
    I_ResumeSong(1);
    updateSound();
    assert(ring[0] == 128 && ring[1024] == output(mix_presence(music,0)));
    _g->snd_MusicVolume = 0;
    updateSound();
    assert(ring[1024] == 128);
    _g->snd_SfxVolume = 15;
    updateSound();
    assert(ring[1024] == output(254));
    _g->snd_MusicVolume = 15;
    fixture = 40000;
    measure = 1;
    delay = 130;
    now += 32;
    updateSound();
    assert(stats.music_samples == 32 && stats.music_clips == 32);
    /* The sustained effect alone now exceeds the lowered knee. */
    assert(stats.refills == 1 && stats.samples == 1919 && stats.limited == 1919);
    assert(stats.first_max == 130 && stats.full_max == 520 && stats.late_blocks == 1);
}
int main(void) {
    arithmetic();
    overlap();
    offsets();
    recovery();
    controls();
    puts("PASS");
}
