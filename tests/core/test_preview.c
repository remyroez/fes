/* fes_sound_preview_t: sounds without a console, and exactly like on one. */

#include "internal.h"
#include "sound_banks.h"
#include "test_util.h"

#define SAMPLES FES_SOUND_PREVIEW_SAMPLES
#define SFX_AT 0x1000
#define BGM_AT 0x2000
#define DMC_AT 0x3000

static fes_sound_preview_t* preview_new(const bytes_t* sfx, const bytes_t* bgm) {
    fes_sound_preview_t* preview = NULL;
    REQUIRE(fes_sound_preview_create(&preview) == FES_OK && preview != NULL);
    if (sfx != NULL) {
        REQUIRE(fes_sound_preview_load_sfx(preview, sfx->data, sfx->size) == FES_OK);
    }
    if (bgm != NULL) {
        REQUIRE(fes_sound_preview_load_bgm(preview, bgm->data, bgm->size) == FES_OK);
    }
    return preview;
}

/* Runs `frames` frames and returns the range of all samples: 0 means silence. */
static int32_t swing(fes_sound_preview_t* preview, uint32_t frames) {
    int16_t low = INT16_MAX;
    int16_t high = INT16_MIN;
    for (uint32_t i = 0U; i < frames; ++i) {
        int16_t pcm[SAMPLES];
        CHECK_INT(fes_sound_preview_step_pcm(preview, pcm), FES_OK);
        for (size_t j = 0U; j < SAMPLES; ++j) {
            low = pcm[j] < low ? pcm[j] : low;
            high = pcm[j] > high ? pcm[j] : high;
        }
    }
    return (int32_t)high - low;
}

/* A cartridge that loads everything at boot, and plays song 0 and later a sound effect. */
static fes_console_t* console_new_with(
    const bytes_t* sfx,
    const bytes_t* bgm,
    const uint8_t* samples,
    size_t sample_size,
    int sfx_id
) {
    wb_t b;
    wb_init(&b);
    wb_data(&b, SFX_AT, sfx->data, sfx->size);
    wb_data(&b, BGM_AT, bgm->data, bgm->size);
    wb_data(&b, DMC_AT, samples, sample_size);
    (void)wb_func(&b, "fes_init", "()");
    (void)API(&b, "fes_apu_dmc_write", 0, DMC_AT, (int)sample_size);
    (void)API(&b, "fes_sfx_load_bank", SFX_AT, (int)sfx->size);
    (void)API(&b, "fes_bgm_load", BGM_AT, (int)bgm->size);
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    wb_if_frame(&b, 1);
    (void)API(&b, "fes_bgm_play", 0, 1);
    wb_end(&b);
    wb_if_frame(&b, 7);
    (void)API(&b, "fes_sfx_play", sfx_id, 3);
    wb_end(&b);
    wb_if_frame(&b, 60);
    (void)API(&b, "fes_sfx_stop", -1);
    (void)API0(&b, "fes_bgm_stop");
    wb_end(&b);
    wb_end(&b);
    fes_console_t* console = console_new(false);
    console_load(console, &b);
    return console;
}

/* Every sample of every sound, including borrowed channels, DMC, and what follows a stop. */
static void test_same_as_console(void) {
    bytes_t sfx = test_sfx();
    bytes_t bgm = test_bgm();
    uint8_t samples[512];
    for (size_t i = 0U; i < sizeof(samples); ++i) {
        samples[i] = (uint8_t)(i * 37U ^ (i >> 3U));
    }
    for (uint32_t id = 0U; id < 5U; ++id) {
        fes_console_t* console =
            console_new_with(&sfx, &bgm, samples, sizeof(samples), (int)id);
        fes_sound_preview_t* preview = preview_new(&sfx, &bgm);
        CHECK_INT(
            fes_sound_preview_set_dmc_memory(preview, samples, sizeof(samples)), FES_OK
        );
        uint32_t different = 0U;
        for (uint32_t frame = 0U; frame < 90U; ++frame) {
            if (frame == 1U) {
                CHECK_INT(fes_sound_preview_play_bgm(preview, 0U, true), FES_OK);
            } else if (frame == 7U) {
                CHECK_INT(fes_sound_preview_play_sfx(preview, id, 3U), FES_OK);
            } else if (frame == 60U) {
                fes_sound_preview_stop(preview);
            }
            console_step(console, 1U);
            int16_t pcm[SAMPLES];
            CHECK_INT(fes_sound_preview_step_pcm(preview, pcm), FES_OK);
            if (memcmp(pcm, fes_get_audio_pcm(console, NULL), sizeof(pcm)) != 0) {
                ++different;
            }
        }
        CHECK_INT(different, 0);
        fes_sound_preview_destroy(preview);
        fes_destroy(console);
    }
    bytes_free(&sfx);
    bytes_free(&bgm);
}

/* The preview has the console's APU but no PPU: MOJO-8 allocates nothing for one. */
static void test_audio_only(void) {
    fes_sound_preview_t* preview = preview_new(NULL, NULL);
    fes_console_t* console = console_new(false);
    CHECK(mojo8_video_is_enabled(console->mojo));
    CHECK(!mojo8_video_is_enabled(preview->mojo));
    uint16_t width = 1U;
    uint16_t height = 1U;
    CHECK_INT(mojo8_video_get_size(preview->mojo, &width, &height), MOJO8_OK);
    CHECK_INT(width, 0);
    CHECK_INT(height, 0);
    CHECK_INT(mojo8_video_set_backdrop_color(preview->mojo, 1U), MOJO8_ERR_INVALID_CONFIG);

    const mojo8_config_t* config = mojo8_get_config(preview->mojo);
    const mojo8_config_t* full = mojo8_get_config(console->mojo);
    CHECK(config->video.on_scanline == NULL && config->video.on_sprite0_hit == NULL);
    CHECK(config->audio.on_dmc_finish == NULL);
    CHECK_INT(config->audio.sample_rate, full->audio.sample_rate);
    CHECK_INT(config->audio.clock_hz, full->audio.clock_hz);
    CHECK_INT(config->audio.dmc_memory_bytes, full->audio.dmc_memory_bytes);
    /* Without VRAM, a state is little more than the DMC memory. */
    CHECK(mojo8_state_size(preview->mojo) < FES_DMC_MEMORY_BYTES + 512U);
    CHECK(mojo8_state_size(console->mojo) > 32768U);
    fes_sound_preview_destroy(preview);
    fes_destroy(console);
}

static void test_playing(void) {
    bytes_t sfx = test_sfx();
    bytes_t bgm = test_bgm();
    fes_sound_preview_t* preview = preview_new(&sfx, &bgm);
    CHECK(!fes_sound_preview_is_playing(preview));
    CHECK_INT(swing(preview, 3U), 0);

    CHECK_INT(fes_sound_preview_play_sfx(preview, 0U, 0U), FES_OK);
    CHECK(fes_sound_preview_is_playing(preview));
    CHECK(swing(preview, 10U) > 1000);
    CHECK(fes_sound_preview_is_playing(preview));
    (void)swing(preview, 1U);
    CHECK(!fes_sound_preview_is_playing(preview)); /* It lasts 10 frames. */
    (void)swing(preview, 30U);
    CHECK(swing(preview, 5U) <= 2);

    CHECK_INT(fes_sound_preview_play_bgm(preview, 0U, false), FES_OK);
    CHECK(swing(preview, 40U) > 1000);
    (void)swing(preview, 1U);
    CHECK(!fes_sound_preview_is_playing(preview));

    CHECK_INT(fes_sound_preview_play_bgm(preview, 0U, true), FES_OK);
    CHECK_INT(fes_sound_preview_play_sfx(preview, 2U, 0U), FES_OK); /* Loops, too. */
    CHECK(swing(preview, 200U) > 1000);
    CHECK(fes_sound_preview_is_playing(preview));
    fes_sound_preview_stop(preview);
    CHECK(!fes_sound_preview_is_playing(preview));
    (void)swing(preview, 30U);
    CHECK(swing(preview, 5U) <= 2);

    /* A sound effect lets the song continue on the other channels, and gives its channel back. */
    fes_sound_preview_t* plain = preview_new(NULL, &bgm);
    CHECK_INT(fes_sound_preview_play_bgm(preview, 2U, true), FES_OK);
    CHECK_INT(fes_sound_preview_play_bgm(plain, 2U, true), FES_OK);
    CHECK_INT(fes_sound_preview_play_sfx(preview, 1U, 0U), FES_OK);
    CHECK(swing(preview, 5U) > 1000);
    CHECK(fes_sound_preview_is_playing(preview));
    CHECK(swing(preview, 20U) > 1000);

    /* A new bank stops the sounds of the old one only. */
    CHECK_INT(fes_sound_preview_load_sfx(preview, sfx.data, sfx.size), FES_OK);
    CHECK(fes_sound_preview_is_playing(preview));
    CHECK_INT(fes_sound_preview_load_bgm(preview, bgm.data, bgm.size), FES_OK);
    CHECK(!fes_sound_preview_is_playing(preview));
    fes_sound_preview_destroy(plain);
    fes_sound_preview_destroy(preview);
    bytes_free(&sfx);
    bytes_free(&bgm);
}

static void test_dmc_memory(void) {
    const sound_t effect = {
        0x10U, {STREAM(FES_SOUND_OP_SAMPLE, 0, 255, FES_SOUND_OP_LENGTH, 30, 15, FES_SOUND_OP_END)}
    };
    bytes_t sfx = make_bank("FSFX", &effect, 1U);
    fes_sound_preview_t* preview = preview_new(&sfx, NULL);
    uint8_t samples[FES_DMC_MEMORY_BYTES + 1U];
    memset(samples, 0xF0, sizeof(samples));
    CHECK_INT(
        fes_sound_preview_set_dmc_memory(preview, samples, sizeof(samples)), FES_ERR_OUT_OF_RANGE
    );
    CHECK_INT(fes_sound_preview_set_dmc_memory(preview, NULL, 1U), FES_ERR_INVALID_ARG);
    CHECK_INT(fes_sound_preview_set_dmc_memory(NULL, samples, 1U), FES_ERR_INVALID_ARG);
    CHECK_INT(fes_sound_preview_set_dmc_memory(preview, samples, FES_DMC_MEMORY_BYTES), FES_OK);
    CHECK_INT(fes_sound_preview_play_sfx(preview, 0U, 0U), FES_OK);
    CHECK(swing(preview, 20U) > 500);
    fes_sound_preview_stop(preview);
    (void)swing(preview, 60U);
    /* Zeros drive the level down to its limit, where it stays. */
    CHECK_INT(fes_sound_preview_set_dmc_memory(preview, NULL, 0U), FES_OK);
    CHECK_INT(fes_sound_preview_play_sfx(preview, 0U, 0U), FES_OK);
    (void)swing(preview, 25U);
    CHECK(swing(preview, 1U) <= 4);
    fes_sound_preview_destroy(preview);
    bytes_free(&sfx);
}

static void test_invalid_input(void) {
    CHECK_INT(fes_sound_preview_create(NULL), FES_ERR_INVALID_ARG);
    fes_sound_preview_destroy(NULL);
    fes_sound_preview_stop(NULL);
    CHECK(!fes_sound_preview_is_playing(NULL));
    int16_t pcm[SAMPLES];
    bytes_t sfx = test_sfx();
    bytes_t bgm = test_bgm();
    CHECK_INT(fes_sound_preview_step_pcm(NULL, pcm), FES_ERR_INVALID_ARG);
    CHECK_INT(fes_sound_preview_load_sfx(NULL, sfx.data, sfx.size), FES_ERR_INVALID_ARG);
    CHECK_INT(fes_sound_preview_load_bgm(NULL, bgm.data, bgm.size), FES_ERR_INVALID_ARG);
    CHECK_INT(fes_sound_preview_play_sfx(NULL, 0U, 0U), FES_ERR_INVALID_ARG);
    CHECK_INT(fes_sound_preview_play_bgm(NULL, 0U, false), FES_ERR_INVALID_ARG);

    fes_sound_preview_t* preview = preview_new(NULL, NULL);
    CHECK_INT(fes_sound_preview_step_pcm(preview, NULL), FES_ERR_INVALID_ARG);
    CHECK_INT(fes_sound_preview_play_sfx(preview, 0U, 0U), FES_ERR_OUT_OF_RANGE); /* No bank. */
    CHECK_INT(fes_sound_preview_play_bgm(preview, 0U, true), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(fes_sound_preview_load_sfx(preview, NULL, 8U), FES_ERR_INVALID_ARG);
    CHECK_INT(fes_sound_preview_load_sfx(preview, bgm.data, bgm.size), FES_ERR_BAD_FORMAT);
    CHECK_INT(fes_sound_preview_load_bgm(preview, sfx.data, sfx.size), FES_ERR_BAD_FORMAT);
    CHECK_INT(fes_sound_preview_load_sfx(preview, sfx.data, sfx.size - 1U), FES_ERR_BAD_FORMAT);

    /* A failure keeps the bank, and what plays. */
    CHECK_INT(fes_sound_preview_load_sfx(preview, sfx.data, sfx.size), FES_OK);
    CHECK_INT(fes_sound_preview_play_sfx(preview, 2U, 0U), FES_OK);
    CHECK_INT(fes_sound_preview_load_sfx(preview, bgm.data, bgm.size), FES_ERR_BAD_FORMAT);
    CHECK_INT(fes_sound_preview_play_sfx(preview, 5U, 0U), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(fes_sound_preview_play_sfx(preview, UINT32_MAX, 0U), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(fes_sound_preview_play_bgm(preview, UINT32_MAX, true), FES_ERR_OUT_OF_RANGE);
    CHECK(swing(preview, 5U) > 1000);
    CHECK(fes_sound_preview_is_playing(preview));
    fes_sound_preview_destroy(preview);
    bytes_free(&sfx);
    bytes_free(&bgm);
}

int main(void) {
    RUN(test_audio_only);
    RUN(test_same_as_console);
    RUN(test_playing);
    RUN(test_dmc_memory);
    RUN(test_invalid_input);
    return test_finish();
}
