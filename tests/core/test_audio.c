/* Audio: direct channel control, the sound driver, and who owns a channel. */

#include "sound_banks.h"
#include "test_util.h"

/* ---- Helpers ---- */

/* Cartridge that runs `count` API calls, each in a given frame. */
typedef struct cue {
    int32_t frame;
    const char* name;
    size_t arg_count;
    int args[6];
} cue_t;

#define SFX_AT 0x1000
#define BGM_AT 0x2000
#define DMC_AT 0x3000

static fes_console_t* cue_console(
    const cue_t* cues,
    size_t count,
    const bytes_t* sfx,
    const bytes_t* bgm,
    uint32_t* slots
) {
    wb_t b;
    wb_init(&b);
    uint8_t samples[512];
    memset(samples, 0xF0, sizeof(samples));
    wb_data(&b, DMC_AT, samples, sizeof(samples));
    (void)wb_func(&b, "fes_init", "()");
    (void)API(&b, "fes_apu_dmc_write", 0, DMC_AT, (int)sizeof(samples));
    if (sfx != NULL) {
        wb_data(&b, SFX_AT, sfx->data, sfx->size);
        (void)API(&b, "fes_sfx_load_bank", SFX_AT, (int)sfx->size);
    }
    if (bgm != NULL) {
        wb_data(&b, BGM_AT, bgm->data, bgm->size);
        (void)API(&b, "fes_bgm_load", BGM_AT, (int)bgm->size);
    }
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    for (size_t i = 0U; i < count; ++i) {
        const int* a = cues[i].args;
        wb_if_frame(&b, cues[i].frame);
        const uint32_t slot =
            wb_api(&b, cues[i].name, cues[i].arg_count, a[0], a[1], a[2], a[3], a[4], a[5]);
        if (slots != NULL) {
            slots[i] = slot;
        }
        wb_end(&b);
    }
    wb_end(&b);
    (void)wb_func(&b, "fes_on_dmc_finish", "()");
    wb_increment(&b, 0U);
    wb_end(&b);
    fes_console_t* console = console_new(false);
    console_load(console, &b);
    return console;
}

/* Rising edges of the left channel through 0 in the next `frames` frames. */
static uint32_t count_cycles(fes_console_t* console, uint32_t frames) {
    uint32_t cycles = 0U;
    bool high = false;
    for (uint32_t i = 0U; i < frames; ++i) {
        console_step(console, 1U);
        const int32_t threshold = pcm_swing(console) / 4;
        const int16_t* pcm = fes_get_audio_pcm(console, NULL);
        for (size_t j = 0U; j < FES_AUDIO_FRAMES_PER_STEP; ++j) {
            const int32_t sample = pcm[2U * j];
            if (!high && sample > threshold) {
                high = true;
                ++cycles;
            } else if (high && sample < -threshold) {
                high = false;
            }
        }
    }
    return cycles;
}

static bool near_value(uint32_t value, uint32_t expected, uint32_t tolerance) {
    if (value + tolerance < expected || value > expected + tolerance) {
        fprintf(stderr, "%u is not near %u\n", value, expected);
        return false;
    }
    return true;
}

static fes_debug_audio_t audio_of(const fes_console_t* console) {
    fes_debug_audio_t audio;
    REQUIRE(fes_debug_get_audio(console, &audio));
    return audio;
}

static fes_apu_owner_t owner_of(const fes_console_t* console, fes_apu_channel_t channel) {
    return audio_of(console).channels[channel].owner;
}

/* ---- Direct control ---- */

static void test_direct_pitch(void) {
    /* A4 on both kinds of tone channels, half a second each. */
    static const cue_t cues[] = {
        {0, "fes_apu_note_to_period", 2U, {0, 69}},
        {0, "fes_apu_note_to_period", 2U, {1, 69}},
        {1, "fes_apu_pulse", 6U, {0, 253, 2, 0x1F, 0, 0}},
        {31, "fes_apu_pulse", 6U, {0, 253, 2, 0x1F, 0, 0x800}},
        {31, "fes_apu_triangle", 3U, {126, 0, 0}},
        {61, "fes_apu_triangle", 3U, {126, 0, 0x800}},
    };
    uint32_t slots[6];
    fes_console_t* console = cue_console(cues, 6U, NULL, NULL, slots);
    console_step(console, 1U);
    CHECK_INT(result(console, slots[0]), 253);
    CHECK_INT(result(console, slots[1]), 126);
    CHECK_INT(pcm_swing(console), 0);
    CHECK(near_value(count_cycles(console, 30U), 220U, 2U));
    CHECK_INT(owner_of(console, FES_APU_PULSE1), FES_APU_OWNER_DIRECT);
    CHECK(near_value(count_cycles(console, 30U), 220U, 3U));
    console_step(console, 30U);
    CHECK(pcm_swing(console) <= 2); /* The triangle stops at a level that the filter removes. */
    fes_destroy(console);
}

static void test_direct_channels(void) {
    /* Each channel alone makes sound, and stops when told to. */
    static const struct {
        cue_t on;
        cue_t off;
    } channels[] = {
        {{1, "fes_apu_pulse", 6U, {0, 400, 0, 0x1F, 0, 0}},
         {10, "fes_apu_pulse", 6U, {0, 400, 0, 0x1F, 0, 0x800}}},
        {{1, "fes_apu_pulse", 6U, {1, 400, 3, 0x4F, 0x18F, 0x3FF}},
         {10, "fes_apu_pulse", 6U, {1, 400, 3, 0x10, 0, 0x3FF}}},
        {{1, "fes_apu_triangle", 3U, {300, 0, 0}}, {10, "fes_apu_triangle", 3U, {300, 0, 0x800}}},
        {{1, "fes_apu_noise", 4U, {202, 0, 0x1F, 0}},
         {10, "fes_apu_noise", 4U, {202, 0, 0x1F, 0x800}}},
        {{1, "fes_apu_dmc_play", 4U, {54, 0, 512, 1}}, {10, "fes_apu_dmc_stop", 0U, {0}}},
        {{1, "fes_apu_dmc_level", 1U, {127}}, {10, "fes_apu_dmc_level", 1U, {127}}},
        /* Length counters end a note without further calls: 6 half frames. */
        {{1, "fes_apu_pulse", 6U, {0, 400, 2, 0x1F, 0, 0x306}}, {10, "fes_btn_held", 1U, {0}}},
        {{1, "fes_apu_noise", 4U, {202, 1, 0x1F, 0x306}}, {10, "fes_btn_held", 1U, {0}}},
        {{1, "fes_apu_triangle", 3U, {300, 0x30C, 0}}, {10, "fes_btn_held", 1U, {0}}},
        {{1, "fes_apu_triangle", 3U, {300, 0, 0x306}}, {10, "fes_btn_held", 1U, {0}}},
    };
    for (size_t i = 0U; i < sizeof(channels) / sizeof(channels[0]); ++i) {
        const cue_t cues[2] = {channels[i].on, channels[i].off};
        uint32_t slots[2];
        fes_console_t* console = cue_console(cues, 2U, NULL, NULL, slots);
        console_step(console, 1U);
        CHECK_INT(pcm_swing(console), 0);
        console_step(console, 1U);
        CHECK(pcm_swing(console) > 500);
        console_step(console, 60U);
        CHECK(pcm_swing(console) <= 2);
        CHECK_INT(result(console, slots[0]), FES_OK);
        CHECK_INT(result(console, slots[1]), FES_OK);
        fes_destroy(console);
    }
}

static void test_dmc(void) {
    static const cue_t cues[] = {
        {1, "fes_apu_dmc_active", 0U, {0}},
        {1, "fes_apu_dmc_play", 4U, {54, 0, 17, 2}}, /* 17 * 8 * 54 cycles: a quarter frame. */
        {2, "fes_apu_dmc_active", 0U, {0}},
        {3, "fes_apu_dmc_play", 4U, {428, 0, 512, 2}}, /* About 59 frames. */
        {4, "fes_apu_dmc_active", 0U, {0}},
        {70, "fes_apu_dmc_play", 4U, {54, 0, 17, 0}}, /* Without IRQ: no callback. */
    };
    uint32_t slots[6];
    fes_console_t* console = cue_console(cues, 6U, NULL, NULL, slots);
    console_step(console, 2U);
    CHECK_INT(peek(console, 0U), 1); /* fes_on_dmc_finish() ran. */
    console_step(console, 3U);
    CHECK_INT(result(console, slots[0]), 0);
    CHECK_INT(result(console, slots[2]), 0);
    CHECK_INT(result(console, slots[4]), 1);
    CHECK(audio_of(console).dmc_active);
    console_step(console, 50U);
    CHECK_INT(peek(console, 0U), 1);
    console_step(console, 10U);
    CHECK_INT(peek(console, 0U), 2);
    CHECK(!audio_of(console).dmc_active);
    console_step(console, 10U);
    CHECK_INT(peek(console, 0U), 2);
    CHECK(!audio_of(console).dmc_active);
    uint8_t memory[FES_DMC_MEMORY_BYTES];
    CHECK(fes_debug_get_dmc_memory(console, memory));
    CHECK(memory[511] == 0xF0U && memory[512] == 0U);
    fes_destroy(console);

    /* A callback that restarts a tiny, fast sample forever is stopped, not endured. */
    wb_t b;
    wb_init(&b);
    (void)wb_func(&b, "fes_init", "()");
    (void)API(&b, "fes_apu_dmc_play", 1, 0, 1, 2);
    wb_end(&b);
    wb_empty(&b, "fes_update");
    (void)wb_func(&b, "fes_on_dmc_finish", "()");
    (void)API(&b, "fes_apu_dmc_play", 1, 0, 1, 2);
    wb_end(&b);
    console = console_new(false);
    console_load(console, &b);
    CHECK_INT(fes_step_frame(console), FES_ERR_TRAP);
    CHECK(strstr(fes_get_last_error(console), "too many samples") != NULL);
    fes_destroy(console);
}

/* ---- Live state of the hardware ---- */

static fes_debug_channel_t channel_of(const fes_console_t* console, fes_apu_channel_t channel) {
    return audio_of(console).channels[channel];
}

static void test_live_envelope(void) {
    static const cue_t cues[] = {
        /* Decays by one step per four quarter frames, which is one frame. 60 half frames long. */
        {1, "fes_apu_pulse", 6U, {0, 400, 2, 0x43, 0, 0x33C}},
        /* A constant volume. The envelope runs unheard, one step per ten quarter frames. */
        {1, "fes_apu_pulse", 6U, {1, 400, 2, 0x40 | 0x10 | 9, 0, 0}},
        {1, "fes_apu_noise", 4U, {202, 0, 0x43, 0x314}}, /* 20 half frames. */
    };
    fes_console_t* console = cue_console(cues, 3U, NULL, NULL, NULL);
    console_step(console, 1U);
    for (size_t i = FES_APU_PULSE1; i <= FES_APU_NOISE; ++i) {
        CHECK(!channel_of(console, (fes_apu_channel_t)i).audible);
    }
    console_step(console, 1U);
    fes_debug_channel_t before = channel_of(console, FES_APU_PULSE1);
    CHECK(before.audible && !before.period_muted);
    CHECK(near_value(before.envelope_decay, 15U, 1U));
    CHECK(near_value(before.length_remaining, 58U, 1U));
    CHECK_INT(before.live_period, 400);
    bool high = false;
    bool low = false;
    for (int frame = 0; frame < 8; ++frame) {
        console_step(console, 1U);
        const fes_debug_channel_t pulse = channel_of(console, FES_APU_PULSE1);
        CHECK_INT(pulse.envelope_decay, before.envelope_decay - 1);
        CHECK_INT(pulse.live_volume, pulse.envelope_decay);
        CHECK_INT(pulse.length_remaining, before.length_remaining - 2);
        CHECK(pulse.audible);
        CHECK(pulse.current_level == 0U || pulse.current_level == pulse.live_volume);
        high = high || pulse.current_level != 0U;
        low = low || pulse.current_level == 0U;
        CHECK_INT(pulse.vol_env, 0x03); /* The settings stay as written. */
        CHECK_INT(pulse.length, 0x13C);

        const fes_debug_channel_t constant = channel_of(console, FES_APU_PULSE2);
        CHECK_INT(constant.live_volume, 9);
        CHECK(near_value(constant.envelope_decay, 15U - (uint32_t)(frame + 2) * 4U / 10U, 1U));
        const fes_debug_channel_t noise = channel_of(console, FES_APU_NOISE);
        CHECK_INT(noise.live_volume, pulse.live_volume);
        CHECK_INT(noise.envelope_decay, pulse.envelope_decay);
        CHECK_INT(noise.length_remaining, pulse.length_remaining - 40);
        CHECK_INT(noise.live_period, 202);
        CHECK_INT(noise.audible, noise.length_remaining > 0U);
        before = pulse;
    }
    CHECK(high && low);
    console_step(console, 10U);
    const fes_debug_channel_t faded = channel_of(console, FES_APU_PULSE1);
    CHECK_INT(faded.envelope_decay, 0);
    CHECK(faded.enabled && !faded.audible && !faded.period_muted); /* Silent, but not muted. */
    CHECK(faded.length_remaining > 0U);
    const fes_debug_channel_t noise = channel_of(console, FES_APU_NOISE);
    CHECK(noise.enabled && !noise.audible);
    CHECK_INT(noise.length_remaining, 0);
    CHECK(channel_of(console, FES_APU_PULSE2).audible);
    console_step(console, 20U);
    CHECK_INT(channel_of(console, FES_APU_PULSE1).length_remaining, 0);
    fes_destroy(console);
}

static void test_live_sweep(void) {
    static const cue_t cues[] = {
        {0, "fes_apu_pulse", 6U, {0, 200, 2, 0x1F, 0x183, 0}}, /* Up by an eighth per half frame. */
        {0, "fes_apu_pulse", 6U, {1, 5, 2, 0x1F, 0, 0}},       /* Too high to be heard. */
    };
    fes_console_t* console = cue_console(cues, 2U, NULL, NULL, NULL);
    uint32_t period = 200U;
    int frames = 0;
    while (true) {
        console_step(console, 1U);
        const fes_debug_channel_t pulse = channel_of(console, FES_APU_PULSE1);
        CHECK_INT(pulse.period, 200); /* As written. */
        CHECK(pulse.enabled);
        CHECK_INT(pulse.audible, !pulse.period_muted);
        CHECK_INT(pulse.period_muted, pulse.live_period + (pulse.live_period >> 3U) > 2047U);
        ++frames;
        if (pulse.period_muted) {
            CHECK_INT(pulse.current_level, 0);
            break;
        }
        CHECK(pulse.live_period > period);
        period = pulse.live_period;
        if (frames > 30) {
            CHECK(false);
            break;
        }
    }
    CHECK(frames > 5);
    /* A muted sweep stays where it is. */
    const fes_debug_channel_t end = channel_of(console, FES_APU_PULSE1);
    console_step(console, 3U);
    CHECK_INT(channel_of(console, FES_APU_PULSE1).live_period, end.live_period);
    CHECK(pcm_swing(console) <= 2);

    const fes_debug_channel_t high = channel_of(console, FES_APU_PULSE2);
    CHECK(high.enabled && high.period_muted && !high.audible);
    CHECK_INT(high.live_volume, 15);
    CHECK_INT(high.live_period, 5);
    fes_destroy(console);
}

static void test_live_triangle(void) {
    static const cue_t cues[] = {
        /* 40 quarter frames by the linear counter, 60 half frames by the length counter. */
        {0, "fes_apu_triangle", 3U, {300, 0x328, 0x33C}},
        {20, "fes_apu_triangle", 3U, {300, 0x80, 0x30A}}, /* Only 10 half frames. */
    };
    fes_console_t* console = cue_console(cues, 2U, NULL, NULL, NULL);
    console_step(console, 1U);
    fes_debug_channel_t before = channel_of(console, FES_APU_TRIANGLE);
    CHECK(before.audible);
    CHECK_INT(before.live_period, 300);
    CHECK(near_value(before.linear_remaining, 37U, 1U)); /* The first quarter frame loads it. */
    CHECK(near_value(before.length_remaining, 58U, 1U));
    while (before.linear_remaining > 4U) {
        console_step(console, 1U);
        const fes_debug_channel_t triangle = channel_of(console, FES_APU_TRIANGLE);
        CHECK(triangle.audible);
        CHECK_INT(triangle.linear_remaining, before.linear_remaining - 4);
        CHECK_INT(triangle.length_remaining, before.length_remaining - 2);
        before = triangle;
    }
    console_step(console, 1U);
    const fes_debug_channel_t halted = channel_of(console, FES_APU_TRIANGLE);
    CHECK_INT(halted.linear_remaining, 0);
    CHECK(halted.enabled && !halted.audible && halted.length_remaining > 0U);
    console_step(console, 3U);
    /* A halted triangle holds its level. */
    CHECK_INT(channel_of(console, FES_APU_TRIANGLE).current_level, halted.current_level);
    while (fes_get_frame_count(console) < 21U) {
        console_step(console, 1U);
    }
    before = channel_of(console, FES_APU_TRIANGLE);
    CHECK(before.length_remaining > 0U);
    /* The control flag halts the length counter, so it stays. */
    console_step(console, 5U);
    CHECK_INT(channel_of(console, FES_APU_TRIANGLE).length_remaining, before.length_remaining);
    CHECK(channel_of(console, FES_APU_TRIANGLE).audible);
    fes_destroy(console);
}

static void test_live_dmc(void) {
    static const cue_t cues[] = {
        {0, "fes_apu_dmc_level", 1U, {64}},
        {1, "fes_apu_dmc_play", 4U, {428, 0, 512, 0}}, /* About 59 frames. */
    };
    fes_console_t* console = cue_console(cues, 2U, NULL, NULL, NULL);
    console_step(console, 1U);
    fes_debug_audio_t audio = audio_of(console);
    CHECK_INT(audio.dmc_level, 64);
    CHECK_INT(audio.channels[FES_APU_DMC].current_level, 64);
    CHECK(!audio.dmc_active && !audio.channels[FES_APU_DMC].audible);
    CHECK_INT(audio.channels[FES_APU_DMC].dmc_bytes_remaining, 0);

    uint32_t left = 513U;
    uint32_t frames = 0U;
    uint32_t moved = 0U;
    uint8_t level = audio.dmc_level;
    while (left > 0U && frames < 100U) {
        console_step(console, 1U);
        ++frames;
        audio = audio_of(console);
        const fes_debug_channel_t dmc = audio.channels[FES_APU_DMC];
        CHECK(dmc.dmc_bytes_remaining < left);
        left = dmc.dmc_bytes_remaining;
        CHECK_INT(dmc.live_period, 428);
        CHECK_INT(dmc.audible, left > 0U);
        CHECK_INT(dmc.enabled, left > 0U);
        CHECK_INT(audio.dmc_active, left > 0U);
        CHECK_INT(dmc.current_level, audio.dmc_level);
        /* Each byte $F0 goes down by four steps of 2 and up again. */
        CHECK(audio.dmc_level >= 56U && audio.dmc_level <= 64U);
        moved += audio.dmc_level != level ? 1U : 0U;
        level = audio.dmc_level;
    }
    CHECK(near_value(frames, 59U, 1U));
    CHECK(moved > 10U);
    CHECK_INT(level, 64); /* Held at the end of the last byte. */
    console_step(console, 2U);
    CHECK_INT(audio_of(console).dmc_level, 64);
    fes_destroy(console);
}

static void test_direct_validation(void) {
    static const struct {
        cue_t cue;
        fes_status_t status;
    } cases[] = {
        {{0, "fes_apu_pulse", 6U, {2, 0, 0, 0, 0, 0}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_pulse", 6U, {0, 2048, 0, 0, 0, 0}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_pulse", 6U, {0, 0, 4, 0, 0, 0}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_pulse", 6U, {0, 0, 0, 0x80, 0, 0}}, FES_ERR_INVALID_ARG},
        {{0, "fes_apu_pulse", 6U, {0, 0, 0, 0, 0x200, 0}}, FES_ERR_INVALID_ARG},
        {{0, "fes_apu_pulse", 6U, {0, 0, 0, 0, 0, 0x1000}}, FES_ERR_INVALID_ARG},
        {{0, "fes_apu_triangle", 3U, {-1, 0, 0}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_triangle", 3U, {0, 0x400, 0}}, FES_ERR_INVALID_ARG},
        {{0, "fes_apu_noise", 4U, {0, 0, 0, 0}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_noise", 4U, {1, 2, 0, 0}}, FES_ERR_INVALID_ARG},
        {{0, "fes_apu_dmc_play", 4U, {54, 4000, 97, 0}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_dmc_play", 4U, {54, INT32_MAX, INT32_MAX, 0}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_dmc_play", 4U, {54, 0, 0, 0}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_dmc_play", 4U, {54, 0, 1, 4}}, FES_ERR_INVALID_ARG},
        {{0, "fes_apu_dmc_write", 3U, {4000, 0, 97}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_dmc_write", 3U, {-1, 0, 1}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_dmc_level", 1U, {128}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_release", 1U, {5}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_note_to_period", 2U, {0, 128}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_apu_note_to_period", 2U, {4, 0}}, FES_ERR_INVALID_ARG},
        {{0, "fes_sfx_play", 2U, {0, 0}}, FES_ERR_OUT_OF_RANGE}, /* No bank is loaded. */
        {{0, "fes_bgm_play", 2U, {0, 0}}, FES_ERR_OUT_OF_RANGE},
        {{0, "fes_sfx_load_bank", 2U, {0, 64}}, FES_ERR_BAD_FORMAT},
        {{0, "fes_bgm_load", 2U, {0, 0}}, FES_ERR_BAD_FORMAT},
        {{0, "fes_apu_note_to_period", 2U, {2, 15}}, 4068},
        {{0, "fes_apu_note_to_period", 2U, {3, 15}}, 54},
    };
    enum { CASES = sizeof(cases) / sizeof(cases[0]) };
    cue_t cues[CASES];
    uint32_t slots[CASES];
    for (size_t i = 0U; i < CASES; ++i) {
        cues[i] = cases[i].cue;
    }
    fes_console_t* console = cue_console(cues, CASES, NULL, NULL, slots);
    console_step(console, 1U);
    for (size_t i = 0U; i < CASES; ++i) {
        if (result(console, slots[i]) != (int32_t)cases[i].status) {
            fprintf(stderr, "case %zu, %s\n", i, cues[i].name);
            CHECK_INT(result(console, slots[i]), cases[i].status);
        }
    }
    CHECK_INT(owner_of(console, FES_APU_PULSE1), FES_APU_OWNER_NONE);
    fes_destroy(console);
}

/* ---- Sound banks ---- */

static void test_bank_validation(void) {
    bytes_t bank = test_sfx();
    uint32_t count = 0U;
    CHECK_INT(fes_sound_bank_validate(FES_SOUND_SFX, bank.data, bank.size, &count), FES_OK);
    CHECK_INT(count, 5);
    CHECK_INT(
        fes_sound_bank_validate(FES_SOUND_BGM, bank.data, bank.size, NULL), FES_ERR_BAD_FORMAT
    );
    bank.data[4] = 2U;
    CHECK_INT(
        fes_sound_bank_validate(FES_SOUND_SFX, bank.data, bank.size, NULL), FES_ERR_UNSUPPORTED
    );
    bank.data[4] = 1U;
    CHECK_INT(
        fes_sound_bank_validate(FES_SOUND_SFX, bank.data, FES_SOUND_BANK_MAX_BYTES + 1U, NULL),
        FES_ERR_LIMIT
    );
    for (size_t size = 0U; size < bank.size; ++size) {
        uint8_t* copy = (uint8_t*)malloc(size + 1U);
        REQUIRE(copy != NULL);
        memcpy(copy, bank.data, size);
        CHECK(fes_sound_bank_validate(FES_SOUND_SFX, copy, size, NULL) != FES_OK);
        free(copy);
    }
    /* Whatever passes the check must also play without trouble; the sanitizers watch. */
    uint32_t random = 99U;
    int accepted = 0;
    fes_console_t* console = NULL;
    for (int i = 0; i < 2000; ++i) {
        const size_t at = 8U + test_random(&random) % (bank.size - 8U);
        const uint8_t before = bank.data[at];
        bank.data[at] = (uint8_t)test_random(&random);
        if (fes_sound_bank_validate(FES_SOUND_SFX, bank.data, bank.size, NULL) == FES_OK) {
            ++accepted;
            if (accepted % 8 == 0) {
                static const cue_t cues[] = {
                    {0, "fes_sfx_play", 2U, {0, 1}}, {0, "fes_sfx_play", 2U, {2, 1}},
                    {0, "fes_sfx_play", 2U, {3, 1}}, {0, "fes_sfx_play", 2U, {4, 1}},
                };
                console = cue_console(cues, 4U, &bank, NULL, NULL);
                console_step(console, 12U);
                fes_destroy(console);
            }
        }
        bank.data[at] = before;
    }
    CHECK(accepted > 0 && accepted < 2000);
    bytes_free(&bank);
}

/* ---- Sound driver ---- */

static void test_bgm_playback(void) {
    bytes_t bgm = test_bgm();
    static const cue_t cues[] = {
        {0, "fes_bgm_play", 2U, {0, 1}},   {100, "fes_bgm_pause", 1U, {1}},
        {120, "fes_bgm_pause", 1U, {0}},   {140, "fes_bgm_stop", 0U, {0}},
        {150, "fes_bgm_play", 2U, {1, 0}}, {170, "fes_bgm_play", 2U, {1, 1}},
        {200, "fes_bgm_play", 2U, {3, 0}},
    };
    uint32_t slots[7];
    fes_console_t* console = cue_console(cues, 7U, NULL, &bgm, slots);
    console_step(console, 1U);
    fes_debug_audio_t audio = audio_of(console);
    CHECK(audio.bgm_playing);
    CHECK_INT(audio.channels[FES_APU_PULSE1].owner, FES_APU_OWNER_BGM);
    CHECK_INT(audio.channels[FES_APU_PULSE1].period, fes_pulse_note_period(69U));
    CHECK_INT(audio.channels[FES_APU_TRIANGLE].owner, FES_APU_OWNER_BGM);
    CHECK_INT(audio.channels[FES_APU_TRIANGLE].period, fes_triangle_note_period(57U));
    CHECK_INT(audio.channels[FES_APU_PULSE2].owner, FES_APU_OWNER_NONE);
    CHECK(pcm_swing(console) > 1000);
    /* Notes change exactly every 20 frames, also across the loop. */
    for (uint32_t frame = 1U; frame < 100U; ++frame) {
        console_step(console, 1U);
        const uint32_t note = frame / 20U % 2U == 0U ? 69U : 81U;
        CHECK_INT(
            audio_of(console).channels[FES_APU_PULSE1].period, fes_pulse_note_period(note)
        );
    }
    console_step(console, 10U);
    CHECK(audio_of(console).bgm_paused);
    CHECK_INT(owner_of(console, FES_APU_PULSE1), FES_APU_OWNER_NONE);
    CHECK(pcm_swing(console) <= 2);
    console_step(console, 11U); /* Resumed. */
    CHECK_INT(owner_of(console, FES_APU_PULSE1), FES_APU_OWNER_BGM);
    CHECK_INT(
        audio_of(console).channels[FES_APU_PULSE1].period, fes_pulse_note_period(81U)
    );
    CHECK(pcm_swing(console) > 1000);
    console_step(console, 25U); /* Stopped. */
    CHECK(!audio_of(console).bgm_playing);
    CHECK(pcm_swing(console) <= 2);
    console_step(console, 14U); /* Frame 159: the tenth of song 1 without looping. */
    CHECK(audio_of(console).bgm_playing);
    console_step(console, 1U);
    CHECK(!audio_of(console).bgm_playing);
    console_step(console, 30U); /* With looping only the part after LOOP repeats. */
    CHECK_INT(audio_of(console).channels[FES_APU_PULSE2].period, fes_pulse_note_period(72U));
    console_step(console, 10U);
    for (size_t i = 0U; i < 6U; ++i) {
        CHECK_INT(result(console, slots[i]), FES_OK);
    }
    CHECK_INT(result(console, slots[6]), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(audio_of(console).bgm_song, 1); /* The failed call changed nothing. */
    fes_destroy(console);
    bytes_free(&bgm);
}

static void test_borrowing(void) {
    bytes_t bgm = test_bgm();
    bytes_t sfx = test_sfx();
    static const cue_t cues[] = {
        {0, "fes_bgm_play", 2U, {0, 1}},
        {5, "fes_sfx_play", 2U, {0, 10}},
        {25, "fes_sfx_play", 2U, {0, 10}}, /* Lasts until frame 34... */
        {27, "fes_sfx_play", 2U, {1, 5}},  /* ...so this weaker one never sounds. */
        {45, "fes_sfx_play", 2U, {0, 10}},
        {47, "fes_sfx_play", 2U, {1, 20}}, /* Takes over until frame 51. */
        {65, "fes_sfx_play", 2U, {0, 10}},
        {67, "fes_sfx_stop", 1U, {0}},
    };
    fes_console_t* console = cue_console(cues, 8U, &sfx, &bgm, NULL);
    fes_console_t* plain = cue_console(cues, 1U, NULL, &bgm, NULL);
    for (uint32_t frame = 0U; frame < 80U; ++frame) {
        console_step(console, 1U);
        console_step(plain, 1U);
        fes_apu_owner_t owner = FES_APU_OWNER_SFX;
        uint32_t note = 93U;
        if (frame >= 47U && frame < 52U) {
            note = 45U;
        } else if (!((frame >= 5U && frame < 15U) || (frame >= 25U && frame < 35U) ||
                     (frame >= 45U && frame < 55U) || (frame >= 65U && frame < 67U))) {
            /* The song has moved on underneath, in step with the undisturbed one. */
            owner = FES_APU_OWNER_BGM;
            note = frame / 20U % 2U == 0U ? 69U : 81U;
        }
        const fes_debug_audio_t audio = audio_of(console);
        CHECK_INT(audio.channels[FES_APU_PULSE1].owner, owner);
        CHECK_INT(audio.channels[FES_APU_PULSE1].period, fes_pulse_note_period(note));
        CHECK_INT(audio.channels[FES_APU_TRIANGLE].owner, FES_APU_OWNER_BGM);
        const size_t pcm_bytes = 2U * FES_AUDIO_FRAMES_PER_STEP * sizeof(int16_t);
        const bool same = memcmp(
                              fes_get_audio_pcm(console, NULL), fes_get_audio_pcm(plain, NULL),
                              pcm_bytes
                          ) == 0;
        if (frame < 5U) {
            CHECK(same);
        } else if (owner == FES_APU_OWNER_SFX) {
            CHECK(!same);
        }
    }
    fes_destroy(console);
    fes_destroy(plain);

    /* The same by ear: a held A4, an A6 on top of it, and the A4 again. */
    static const cue_t held[] = {
        {0, "fes_bgm_play", 2U, {2, 0}}, {10, "fes_sfx_play", 2U, {0, 0}},
    };
    console = cue_console(held, 2U, &sfx, &bgm, NULL);
    CHECK(near_value(count_cycles(console, 10U), 73U, 2U));
    CHECK(near_value(count_cycles(console, 10U), 293U, 3U));
    CHECK(near_value(count_cycles(console, 60U), 440U, 3U));
    fes_destroy(console);
    bytes_free(&bgm);
    bytes_free(&sfx);
}

/* A note that starts while SFX owns DMC must not start late when BGM returns. */
static void test_dmc_borrowing(void) {
    const sound_t song = {
        0x10U, {STREAM(FES_SOUND_OP_SAMPLE, 0, 12, FES_SOUND_OP_LENGTH, 2, 0,
                       FES_SOUND_OP_LENGTH, 4, 0, 0, FES_SOUND_OP_END)}
    };
    const sound_t effect = {
        0x10U, {STREAM(FES_SOUND_OP_SAMPLE, 1, 12, FES_SOUND_OP_LENGTH, 3, 1, FES_SOUND_OP_END)}
    };
    bytes_t bgm = make_bank("FBGM", &song, 1U);
    bytes_t sfx = make_bank("FSFX", &effect, 1U);
    static const cue_t cues[] = {
        {0, "fes_bgm_play", 2U, {0, 0}},
        {1, "fes_sfx_play", 2U, {0, 1}},
        {7, "fes_apu_dmc_stop", 0U, {0}},
        {8, "fes_apu_release", 1U, {FES_APU_DMC}},
    };
    fes_console_t* console = cue_console(cues, 4U, &sfx, &bgm, NULL);
    for (int frame = 0; frame <= 8; ++frame) {
        console_step(console, 1U);
        const fes_debug_audio_t audio = audio_of(console);
        const bool borrowed = frame >= 1 && frame <= 3;
        CHECK_INT(
            audio.channels[FES_APU_DMC].owner,
            borrowed ? FES_APU_OWNER_SFX : frame == 7 ? FES_APU_OWNER_DIRECT : FES_APU_OWNER_BGM
        );
        CHECK_INT(audio.dmc_active, frame == 0 || borrowed || frame == 6);
        if (audio.dmc_active) {
            CHECK_INT(audio.channels[FES_APU_DMC].dmc_offset, borrowed ? 64 : 0);
        }
    }
    fes_destroy(console);
    bytes_free(&sfx);
    bytes_free(&bgm);
}

static void test_voice_limit(void) {
    sound_t sounds[9] = {0};
    uint8_t notes[9][4];
    for (uint8_t i = 0U; i < 9U; ++i) {
        notes[i][0] = FES_SOUND_OP_LENGTH;
        notes[i][1] = 30U;
        notes[i][2] = (uint8_t)(60U + i);
        notes[i][3] = FES_SOUND_OP_END;
        sounds[i].mask = 1U;
        sounds[i].streams[0] = (stream_t){notes[i], sizeof(notes[i])};
    }
    bytes_t sfx = make_bank("FSFX", sounds, 9U);
    static const cue_t cues[] = {
        {0, "fes_sfx_play", 2U, {0, 2}}, {0, "fes_sfx_play", 2U, {1, 2}},
        {0, "fes_sfx_play", 2U, {2, 2}}, {0, "fes_sfx_play", 2U, {3, 2}},
        {0, "fes_sfx_play", 2U, {4, 2}}, {0, "fes_sfx_play", 2U, {5, 2}},
        {0, "fes_sfx_play", 2U, {6, 2}}, {0, "fes_sfx_play", 2U, {7, 2}},
        {1, "fes_sfx_play", 2U, {8, 1}}, /* Too weak. */
        {2, "fes_sfx_play", 2U, {8, 2}}, /* Replaces the oldest, 0. */
        {3, "fes_sfx_stop", 1U, {0}},
        {4, "fes_sfx_play", 2U, {1, 2}}, /* Restart wins the tie. */
        {5, "fes_sfx_stop", 1U, {1}},
    };
    static const uint32_t winners[] = {67U, 67U, 68U, 68U, 61U, 68U};
    uint32_t slots[sizeof(cues) / sizeof(cues[0])];
    fes_console_t* console = cue_console(cues, sizeof(cues) / sizeof(cues[0]), &sfx, NULL, slots);
    for (size_t i = 0U; i < sizeof(winners) / sizeof(winners[0]); ++i) {
        console_step(console, 1U);
        const fes_debug_audio_t audio = audio_of(console);
        CHECK_INT(audio.sfx_active_count, i == 5U ? 7 : 8);
        CHECK_INT(audio.channels[FES_APU_PULSE1].period, fes_pulse_note_period(winners[i]));
    }
    CHECK_INT(result(console, slots[8]), FES_ERR_LIMIT);
    CHECK_INT(result(console, slots[9]), FES_OK);
    fes_destroy(console);
    bytes_free(&sfx);
}

static void test_direct_ownership(void) {
    bytes_t bgm = test_bgm();
    bytes_t sfx = test_sfx();
    static const cue_t cues[] = {
        {0, "fes_bgm_play", 2U, {0, 1}},
        {5, "fes_apu_pulse", 6U, {0, 1000, 2, 0x1F, 0, 0}},
        {10, "fes_apu_release", 1U, {0}},
        {15, "fes_apu_pulse", 6U, {0, 1000, 2, 0x1F, 0, 0}},
        {20, "fes_sfx_play", 2U, {0, 0}}, /* A new sound claims its channels back. */
        {40, "fes_apu_pulse", 6U, {0, 1000, 2, 0x1F, 0, 0}},
        {45, "fes_bgm_play", 2U, {0, 1}},
        {50, "fes_apu_noise", 4U, {100, 0, 0x1F, 0}},
        {55, "fes_apu_release", 1U, {-1}},
    };
    fes_console_t* console = cue_console(cues, 9U, &sfx, &bgm, NULL);
    for (uint32_t frame = 0U; frame < 60U; ++frame) {
        console_step(console, 1U);
        const bool direct = (frame >= 5U && frame < 10U) || (frame >= 15U && frame < 20U) ||
                            (frame >= 40U && frame < 45U);
        const bool effect = frame >= 20U && frame < 30U;
        CHECK_INT(
            owner_of(console, FES_APU_PULSE1),
            direct ? FES_APU_OWNER_DIRECT : effect ? FES_APU_OWNER_SFX : FES_APU_OWNER_BGM
        );
        CHECK_INT(
            owner_of(console, FES_APU_NOISE),
            frame >= 50U && frame < 55U ? FES_APU_OWNER_DIRECT : FES_APU_OWNER_NONE
        );
        if (direct) {
            CHECK_INT(audio_of(console).channels[FES_APU_PULSE1].period, 1000);
        }
    }
    fes_destroy(console);
    bytes_free(&bgm);
    bytes_free(&sfx);
}

static void test_effects(void) {
    bytes_t sfx = test_sfx();
    static const cue_t cues[] = {
        {0, "fes_sfx_play", 2U, {2, 0}},  {40, "fes_sfx_stop", 1U, {2}},
        {50, "fes_sfx_play", 2U, {4, 0}}, {60, "fes_sfx_play", 2U, {3, 255}},
        {80, "fes_sfx_play", 2U, {5, 0}}, {80, "fes_sfx_play", 2U, {0, 256}},
        {80, "fes_sfx_play", 2U, {2, 0}}, {81, "fes_sfx_stop", 1U, {-1}},
        {81, "fes_sfx_stop", 1U, {-2}},
    };
    uint32_t slots[9];
    fes_console_t* console = cue_console(cues, 9U, &sfx, NULL, slots);
    console_step(console, 40U);
    CHECK_INT(audio_of(console).sfx_active_count, 1);
    CHECK_INT(owner_of(console, FES_APU_PULSE2), FES_APU_OWNER_SFX);
    console_step(console, 1U);
    CHECK_INT(audio_of(console).sfx_active_count, 0);
    CHECK_INT(owner_of(console, FES_APU_PULSE2), FES_APU_OWNER_NONE);
    console_step(console, 10U);
    CHECK_INT(audio_of(console).sfx_active_count, 0);

    console_step(console, 10U); /* Frame 60: all channels. */
    fes_debug_audio_t audio = audio_of(console);
    for (size_t i = 0U; i < FES_APU_CHANNEL_COUNT; ++i) {
        CHECK_INT(audio.channels[i].owner, FES_APU_OWNER_SFX);
        CHECK(audio.channels[i].enabled || i == FES_APU_DMC);
    }
    CHECK_INT(audio.channels[FES_APU_PULSE1].vol_env, 4);
    CHECK_INT(audio.channels[FES_APU_PULSE1].duty, 3);
    CHECK_INT(audio.channels[FES_APU_PULSE1].sweep, 0x9A);
    CHECK_INT(audio.channels[FES_APU_NOISE].period, 64);
    CHECK_INT(audio.channels[FES_APU_NOISE].duty, 1);
    CHECK_INT(audio.channels[FES_APU_DMC].dmc_offset, 64);
    CHECK_INT(audio.channels[FES_APU_DMC].dmc_length, 33);
    CHECK_INT(audio.channels[FES_APU_DMC].period, 54);
    CHECK_INT(peek(console, 0U), 0); /* The driver's samples do not call the cartridge. */
    console_step(console, 4U);
    CHECK_INT(audio_of(console).channels[FES_APU_PULSE1].period, 0x200);
    console_step(console, 4U);
    audio = audio_of(console);
    for (size_t i = 0U; i < FES_APU_CHANNEL_COUNT; ++i) {
        CHECK_INT(audio.channels[i].owner, FES_APU_OWNER_NONE);
    }
    console_step(console, 12U);
    CHECK_INT(audio_of(console).sfx_active_count, 1);
    CHECK_INT(result(console, slots[4]), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(result(console, slots[5]), FES_ERR_OUT_OF_RANGE);
    console_step(console, 1U);
    CHECK_INT(audio_of(console).sfx_active_count, 0);
    CHECK_INT(result(console, slots[8]), FES_ERR_OUT_OF_RANGE);

    /* The history ends with the last frame. */
    static int16_t history[2U * FES_DEBUG_PCM_HISTORY_FRAMES];
    CHECK_INT(
        fes_debug_get_pcm_history(console, history, FES_DEBUG_PCM_HISTORY_FRAMES),
        FES_DEBUG_PCM_HISTORY_FRAMES
    );
    const size_t last = 2U * (FES_DEBUG_PCM_HISTORY_FRAMES - FES_AUDIO_FRAMES_PER_STEP);
    CHECK(
        memcmp(
            history + last, fes_get_audio_pcm(console, NULL),
            2U * FES_AUDIO_FRAMES_PER_STEP * sizeof(int16_t)
        ) == 0
    );
    fes_destroy(console);
    bytes_free(&sfx);
}

/* 256 effects that share one stream of nearly 64 KiB, almost all of it without a wait. */
static void test_long_streams(void) {
    bytes_t bank = {NULL, 0U, 0U};
    bytes_add(&bank, "FSFX", 4U);
    bytes_u8(&bank, FES_SOUND_VERSION);
    bytes_u8(&bank, 0U);
    bytes_u8(&bank, 0U);
    bytes_u8(&bank, 1U); /* 256 entries, */
    const uint32_t entries = 8U + 4U * 256U;
    for (uint32_t i = 0U; i < 256U; ++i) {
        bytes_u32le(&bank, entries); /* which are all the same: */
    }
    bytes_u32le(&bank, 0x03U); /* both pulse channels */
    bytes_u32le(&bank, entries + 12U);
    bytes_u32le(&bank, entries + 12U);
    while (bank.size < FES_SOUND_BANK_MAX_BYTES - 2U) {
        bytes_u8(&bank, FES_SOUND_OP_DUTY);
        bytes_u8(&bank, 1U);
    }
    bytes_u8(&bank, 69U);
    bytes_u8(&bank, FES_SOUND_OP_END);
    CHECK_INT(bank.size, FES_SOUND_BANK_MAX_BYTES);
    uint32_t count = 0U;
    /* The same bytes must be rechecked under the stricter DMC note limit. */
    bank.data[entries] = 0x11U;
    CHECK_INT(
        fes_sound_bank_validate(FES_SOUND_SFX, bank.data, bank.size, NULL), FES_ERR_BAD_FORMAT
    );
    bank.data[entries] = 0x03U;
    CHECK_INT(fes_sound_bank_validate(FES_SOUND_SFX, bank.data, bank.size, &count), FES_OK);
    CHECK_INT(count, 256);

    /* The bank is too large for the page that cue_console() uses. */
    wb_t b;
    wb_init(&b);
    b.min_pages = 2U;
    wb_data(&b, 0x10000U, bank.data, bank.size);
    (void)wb_func(&b, "fes_init", "()");
    const uint32_t load = API(&b, "fes_sfx_load_bank", 0x10000, (int)bank.size);
    const uint32_t play = API(&b, "fes_sfx_play", 255, 0);
    wb_end(&b);
    wb_empty(&b, "fes_update");
    fes_console_t* console = console_new(false);
    console_load(console, &b);
    CHECK_INT(result(console, load), FES_OK);
    CHECK_INT(result(console, play), FES_OK);
    console_step(console, 1U); /* All of it runs in the first frame. */
    CHECK_INT(owner_of(console, FES_APU_PULSE1), FES_APU_OWNER_SFX);
    CHECK_INT(audio_of(console).channels[FES_APU_PULSE1].duty, 1);
    CHECK(pcm_swing(console) > 1000);
    console_step(console, 1U);
    CHECK_INT(audio_of(console).sfx_active_count, 0);
    fes_destroy(console);
    bytes_free(&bank);
}

/* SWEEP waits for the next NOTE or PERIOD, whatever else is written to the channel meanwhile. */
static void test_sweep_timing(void) {
    const sound_t sounds[] = {
        {0x01U,
         {STREAM(FES_SOUND_OP_SWEEP, 0x91, 60, FES_SOUND_OP_SWEEP, 0xA2, FES_SOUND_OP_VOLUME, 0x15,
                 FES_SOUND_OP_HOLD, 1, 62, FES_SOUND_OP_SWEEP, 0xB3, FES_SOUND_OP_DUTY, 1,
                 FES_SOUND_OP_HOLD, 1, FES_SOUND_OP_PERIOD, 0, 2, FES_SOUND_OP_HOLD, 1,
                 FES_SOUND_OP_END)}},
    };
    static const uint8_t sweeps[] = {0x91U, 0x91U, 0xA2U, 0xA2U, 0xB3U};
    bytes_t sfx = make_bank("FSFX", sounds, 1U);
    static const cue_t cues[] = {{0, "fes_sfx_play", 2U, {0, 0}}};
    fes_console_t* console = cue_console(cues, 1U, &sfx, NULL, NULL);
    for (size_t i = 0U; i < sizeof(sweeps); ++i) {
        console_step(console, 1U);
        CHECK_INT(audio_of(console).channels[FES_APU_PULSE1].sweep, sweeps[i]);
    }
    fes_destroy(console);
    bytes_free(&sfx);
}

int main(void) {
    RUN(test_direct_pitch);
    RUN(test_direct_channels);
    RUN(test_dmc);
    RUN(test_live_envelope);
    RUN(test_live_sweep);
    RUN(test_live_triangle);
    RUN(test_live_dmc);
    RUN(test_direct_validation);
    RUN(test_bank_validation);
    RUN(test_bgm_playback);
    RUN(test_borrowing);
    RUN(test_dmc_borrowing);
    RUN(test_voice_limit);
    RUN(test_direct_ownership);
    RUN(test_effects);
    RUN(test_long_streams);
    RUN(test_sweep_timing);
    return test_finish();
}
