/*
 * Smoke test of the MOJO-8 package by itself, without FES: that it resolves and links, and that what
 * FES relies on since v0.1.1 works (inspection getters, bulk pattern upload, audio-only contexts).
 */

#include <mojo8/mojo8.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH 256U
#define HEIGHT 240U
#define PCM_FRAMES (44100U / 60U)
#define TILE_PIXELS 64U

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            ++failures;                                                           \
            fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #condition); \
        }                                                                         \
    } while (0)

/* Counts what a context allocates. */
typedef struct heap {
    size_t live_blocks;
    size_t bytes;
} heap_t;

static void* heap_alloc(size_t size, void* user_data) {
    heap_t* heap = (heap_t*)user_data;
    ++heap->live_blocks;
    heap->bytes += size;
    return malloc(size);
}

static void heap_free(void* block, void* user_data) {
    heap_t* heap = (heap_t*)user_data;
    if (block != NULL) {
        --heap->live_blocks;
    }
    free(block);
}

/* The hardware of docs/spec.md section 2, with or without the PPU. */
static mojo8_config_t make_config(bool with_video, heap_t* heap) {
    mojo8_config_t config = {
        .video = {
            .width = WIDTH,
            .height = HEIGHT,
            .tile_width = 8U,
            .tile_height = 8U,
            .attribute_cell_width = 16U,
            .attribute_cell_height = 16U,
            .palette_size = 64U,
            .bg_palette_count = 4U,
            .obj_palette_count = 4U,
            .colors_per_palette = 4U,
            .pattern_table_count = 2U,
            .tiles_per_pattern_table = 256U,
            .nametable_count = 2U,
            .max_sprites = 64U,
            .max_sprites_per_scanline = 8U,
        },
        .audio = {
            .sample_rate = 44100U,
            .clock_hz = 1789773U,
            .output_channels = 2U,
            .pulse_channels = 2U,
            .triangle_channels = 1U,
            .noise_channels = 1U,
            .dmc_channels = 1U,
            .dmc_memory_bytes = 4096U,
            .mixer = MOJO8_AUDIO_MIXER_NES_NONLINEAR,
            .frame_seq_mode = MOJO8_AUDIO_FRAME_SEQ_4_STEP,
            .enable_filter = true,
        },
        .allocator = {.alloc = heap_alloc, .free = heap_free, .user_data = heap},
    };
    if (!with_video) {
        memset(&config.video, 0, sizeof(config.video));
    }
    return config;
}

static mojo8_context_t* create(bool with_video, heap_t* heap) {
    const mojo8_config_t config = make_config(with_video, heap);
    mojo8_context_t* ctx = NULL;
    if (mojo8_config_validate(&config) != MOJO8_OK || mojo8_create(&config, &ctx) != MOJO8_OK) {
        fprintf(stderr, "cannot create a context\n");
        exit(1);
    }
    return ctx;
}

/* Starts a decaying, sweeping note, a triangle, noise, and a sample. */
static void start_sounds(mojo8_context_t* ctx) {
    const mojo8_pulse_params_t pulse = {
        .enabled = true,
        .timer_period = mojo8_audio_mhz_to_pulse_period(1789773U, 440000U),
        .duty = MOJO8_DUTY_50,
        .envelope = {.volume_or_period = 3U, .restart = true},
        .sweep = {.enabled = true, .shift = 3U, .reload = true},
        .length_enabled = true,
        .length_counter = 60U,
        .reload_length = true,
    };
    const mojo8_triangle_params_t triangle = {
        .enabled = true,
        .timer_period = 300U,
        .linear_enabled = true,
        .linear_reload = 40U,
        .reload_linear = true,
    };
    const mojo8_noise_params_t noise = {
        .enabled = true,
        .timer_period = 202U,
        .envelope = {.constant_volume = true, .volume_or_period = 6U},
    };
    uint8_t samples[64];
    memset(samples, 0xF0, sizeof(samples));
    const mojo8_dmc_play_t sample = {.timer_period = 428U, .sample_length = sizeof(samples)};
    CHECK(mojo8_audio_set_pulse(ctx, 0U, &pulse) == MOJO8_OK);
    CHECK(mojo8_audio_set_triangle(ctx, 0U, &triangle) == MOJO8_OK);
    CHECK(mojo8_audio_set_noise(ctx, 0U, &noise) == MOJO8_OK);
    CHECK(mojo8_audio_dmc_write_memory(ctx, 0U, samples, sizeof(samples)) == MOJO8_OK);
    CHECK(mojo8_audio_dmc_set_level(ctx, 0U, 64U) == MOJO8_OK);
    CHECK(mojo8_audio_dmc_start(ctx, 0U, &sample) == MOJO8_OK);
}

static void check_state_round_trip(mojo8_context_t* ctx) {
    const size_t size = mojo8_state_size(ctx);
    uint8_t* state = (uint8_t*)malloc(size);
    if (size == 0U || state == NULL) {
        CHECK(false);
        free(state);
        return;
    }
    size_t written = 0U;
    CHECK(mojo8_state_save(ctx, state, size, &written) == MOJO8_OK);
    CHECK(written == size);
    CHECK(mojo8_state_load(ctx, state, written) == MOJO8_OK);
    free(state);
}

/* Reads a decimal number without a sign, spaces, or leading zeros, and moves `text` behind it. */
static bool parse_number(const char** text, uint32_t* out) {
    const char* p = *text;
    uint32_t value = 0U;
    if (*p < '0' || *p > '9' || (*p == '0' && p[1] >= '0' && p[1] <= '9')) {
        return false;
    }
    for (; *p >= '0' && *p <= '9'; ++p) {
        if (value > 99999U) {
            return false;
        }
        value = value * 10U + (uint32_t)(*p - '0');
    }
    *text = p;
    *out = value;
    return true;
}

/* Whether `text` is "major.minor.patch" and not older than what FES needs, 0.1.1. */
static bool version_is_supported(const char* text) {
    static const uint32_t minimum[3] = {0U, 1U, 1U};
    uint32_t version[3];
    for (size_t i = 0U; i < 3U; ++i) {
        if ((i > 0U && *text++ != '.') || !parse_number(&text, &version[i])) {
            return false;
        }
    }
    if (*text != '\0') {
        return false;
    }
    for (size_t i = 0U; i < 3U; ++i) {
        if (version[i] != minimum[i]) {
            return version[i] > minimum[i];
        }
    }
    return true;
}

static void check_version(void) {
    static const char* const good[] = {"0.1.1", "0.1.2", "0.1.10", "0.2.0", "1.0.0"};
    static const char* const bad[] = {
        "", "0.1.0", "0.0.9", "0.1", "0.1.", "0.1.1.0", "0.1.1x", "v0.1.1", "0.1.-1", "0.01.1",
        "0.1.99999999999",
    };
    for (size_t i = 0U; i < sizeof(good) / sizeof(good[0]); ++i) {
        CHECK(version_is_supported(good[i]));
    }
    for (size_t i = 0U; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        CHECK(!version_is_supported(bad[i]));
    }
    if (!version_is_supported(mojo8_version_string())) {
        ++failures;
        fprintf(stderr, "MOJO-8 '%s' is not 0.1.1 or later\n", mojo8_version_string());
    }
}

/* Whether tiles 253..255 of table 1 are exactly `tiles`. */
static bool last_tiles_are(const mojo8_context_t* ctx, const uint8_t tiles[3U * TILE_PIXELS]) {
    for (uint16_t i = 0U; i < 3U; ++i) {
        uint8_t pixels[TILE_PIXELS];
        if (mojo8_video_get_pattern_tile(
                ctx, 1U, (uint16_t)(253U + i), pixels, sizeof(pixels)
            ) != MOJO8_OK ||
            memcmp(pixels, tiles + i * TILE_PIXELS, sizeof(pixels)) != 0) {
            return false;
        }
    }
    return true;
}

static void check_video(mojo8_context_t* ctx) {
    static uint8_t frame[WIDTH * HEIGHT];
    CHECK(mojo8_video_is_enabled(ctx));
    CHECK(mojo8_video_set_backdrop_color(ctx, 33U) == MOJO8_OK);
    CHECK(mojo8_step_frame(ctx) == MOJO8_OK);
    CHECK(mojo8_video_render(ctx, frame, WIDTH) == MOJO8_OK);
    CHECK(frame[0] == 33U);

    /* Bulk upload: the last three tiles of table 1, all different. */
    uint8_t tiles[3U * TILE_PIXELS];
    for (size_t i = 0U; i < sizeof(tiles); ++i) {
        tiles[i] = (uint8_t)((i * 7U + i / 8U + i / TILE_PIXELS) % 4U);
    }
    CHECK(memcmp(tiles, tiles + TILE_PIXELS, TILE_PIXELS) != 0);
    CHECK(memcmp(tiles, tiles + 2U * TILE_PIXELS, TILE_PIXELS) != 0);
    CHECK(memcmp(tiles + TILE_PIXELS, tiles + 2U * TILE_PIXELS, TILE_PIXELS) != 0);
    CHECK(mojo8_video_write_pattern_tiles(ctx, 1U, 253U, tiles, 3U) == MOJO8_OK);
    CHECK(last_tiles_are(ctx, tiles));
    /* It is atomic: one bad pixel at the end, or one tile too many, changes nothing. */
    uint8_t bad[3U * TILE_PIXELS] = {0U};
    bad[sizeof(bad) - 1U] = 4U;
    CHECK(mojo8_video_write_pattern_tiles(ctx, 1U, 253U, bad, 3U) == MOJO8_ERR_OUT_OF_RANGE);
    CHECK(last_tiles_are(ctx, tiles));
    CHECK(mojo8_video_write_pattern_tiles(ctx, 1U, 254U, tiles, 3U) == MOJO8_ERR_OUT_OF_RANGE);
    CHECK(last_tiles_are(ctx, tiles));
    CHECK(mojo8_video_write_pattern_tiles(ctx, 1U, 0U, NULL, 0U) == MOJO8_OK);
    CHECK(last_tiles_are(ctx, tiles));

    /* Registers, palettes, nametables, and sprites. */
    static const uint8_t colors[4] = {0U, 1U, 2U, 63U};
    static const mojo8_video_mask_t mask = {.show_bg = true, .clip_sprites_left = true};
    static const mojo8_sprite_t sprite = {
        .x = 300U, .y = 20U, .tile_index = 255U, .palette = 3U, .flags = MOJO8_SPRITE_FLAG_FLIP_V,
    };
    CHECK(mojo8_video_set_bg_scroll(ctx, 511U, 479U) == MOJO8_OK);
    CHECK(mojo8_video_set_mirroring(ctx, MOJO8_MIRROR_VERTICAL) == MOJO8_OK);
    CHECK(mojo8_video_set_sprite_mode(ctx, MOJO8_SPRITE_MODE_8X16) == MOJO8_OK);
    CHECK(mojo8_video_set_bg_pattern_table(ctx, 1U) == MOJO8_OK);
    CHECK(mojo8_video_set_mask(ctx, &mask) == MOJO8_OK);
    CHECK(mojo8_video_set_bg_palette(ctx, 2U, colors, 4U) == MOJO8_OK);
    CHECK(mojo8_video_set_obj_palette(ctx, 3U, colors, 4U) == MOJO8_OK);
    CHECK(mojo8_video_set_nametable_tile(ctx, 1U, 31U, 29U, 200U) == MOJO8_OK);
    CHECK(mojo8_video_set_nametable_block(ctx, 1U, 15U, 14U, 3U) == MOJO8_OK);
    CHECK(mojo8_video_set_sprite(ctx, 63U, &sprite) == MOJO8_OK);

    mojo8_video_registers_t registers;
    CHECK(mojo8_video_get_registers(ctx, &registers) == MOJO8_OK);
    CHECK(registers.bg_scroll_x == 511U && registers.bg_scroll_y == 479U);
    CHECK(registers.sprite_offset_x == 0 && registers.sprite_offset_y == 0);
    CHECK(registers.mirroring == MOJO8_MIRROR_VERTICAL);
    CHECK(registers.sprite_mode == MOJO8_SPRITE_MODE_8X16);
    CHECK(registers.backdrop_color == 33U);
    CHECK(registers.bg_pattern_table == 1U && registers.obj_pattern_table == 0U);
    mojo8_video_mask_t live_mask;
    CHECK(mojo8_video_get_mask(ctx, &live_mask) == MOJO8_OK);
    CHECK(live_mask.show_bg && !live_mask.show_sprites);
    CHECK(!live_mask.clip_bg_left && live_mask.clip_sprites_left);
    mojo8_video_status_t status = {true, true};
    CHECK(mojo8_video_get_status(ctx, &status) == MOJO8_OK);
    CHECK(!status.sprite_0_hit && !status.sprite_overflow);
    uint8_t palette[4];
    CHECK(mojo8_video_get_bg_palette(ctx, 2U, palette, 4U) == MOJO8_OK);
    CHECK(memcmp(palette, colors, sizeof(palette)) == 0);
    CHECK(mojo8_video_get_obj_palette(ctx, 3U, palette, 4U) == MOJO8_OK);
    CHECK(memcmp(palette, colors, sizeof(palette)) == 0);
    static uint16_t nametable[960];
    static uint8_t blocks[240];
    CHECK(mojo8_video_read_nametable_tiles(ctx, 1U, nametable, 960U) == MOJO8_OK);
    CHECK(nametable[959] == 200U && nametable[958] == 0U);
    CHECK(mojo8_video_read_nametable_blocks(ctx, 1U, blocks, 240U) == MOJO8_OK);
    CHECK(blocks[239] == 3U && blocks[238] == 0U);
    mojo8_sprite_t live_sprite;
    CHECK(mojo8_video_get_sprite(ctx, 63U, &live_sprite) == MOJO8_OK);
    CHECK(live_sprite.x == 300U && live_sprite.y == 20U && live_sprite.tile_index == 255U);
    CHECK(live_sprite.palette == 3U && live_sprite.flags == MOJO8_SPRITE_FLAG_FLIP_V);
    CHECK(mojo8_video_get_sprite(ctx, 0U, &live_sprite) == MOJO8_OK);
    CHECK(live_sprite.y == MOJO8_SPRITE_HIDDEN_Y);
}

/* What the getters report after `start_sounds()` and three frames. */
static void check_audio_status(const mojo8_context_t* ctx) {
    mojo8_pulse_status_t pulse;
    CHECK(mojo8_audio_get_pulse_status(ctx, 0U, &pulse) == MOJO8_OK);
    CHECK(pulse.enabled && pulse.audible && !pulse.period_muted);
    CHECK(pulse.envelope_decay > 0U && pulse.envelope_decay < 15U);
    CHECK(pulse.volume == pulse.envelope_decay);
    CHECK(pulse.timer_period > 253U); /* Moved by the sweep. */
    CHECK(pulse.length_remaining > 0U && pulse.length_remaining < 60U);
    mojo8_triangle_status_t triangle;
    CHECK(mojo8_audio_get_triangle_status(ctx, 0U, &triangle) == MOJO8_OK);
    CHECK(triangle.running && triangle.timer_period == 300U);
    CHECK(triangle.linear_remaining > 0U && triangle.linear_remaining < 40U);
    mojo8_noise_status_t noise;
    CHECK(mojo8_audio_get_noise_status(ctx, 0U, &noise) == MOJO8_OK);
    CHECK(noise.audible && noise.volume == 6U && noise.timer_period == 202U);
    mojo8_dmc_status_t dmc;
    CHECK(mojo8_audio_get_dmc_status(ctx, 0U, &dmc) == MOJO8_OK);
    CHECK(dmc.active && dmc.level <= 64U && dmc.level >= 56U);
    CHECK(dmc.bytes_remaining > 0U && dmc.bytes_remaining < 64U);
    CHECK(mojo8_audio_get_pulse_status(ctx, 2U, &pulse) == MOJO8_ERR_OUT_OF_RANGE);
}

int main(void) {
    check_version();

    heap_t full_heap = {0U, 0U};
    heap_t audio_heap = {0U, 0U};
    mojo8_context_t* full = create(true, &full_heap);
    mojo8_context_t* audio = create(false, &audio_heap);
    check_video(full);

    /* Without the PPU, video calls fail cleanly, and nothing is allocated for it. */
    static uint8_t frame[WIDTH * HEIGHT];
    static const uint8_t pixels[TILE_PIXELS] = {0U};
    uint16_t width = 1U;
    uint16_t height = 1U;
    CHECK(!mojo8_video_is_enabled(audio));
    CHECK(mojo8_video_get_size(audio, &width, &height) == MOJO8_OK);
    CHECK(width == 0U && height == 0U);
    CHECK(mojo8_video_render(audio, frame, WIDTH) == MOJO8_ERR_INVALID_CONFIG);
    CHECK(mojo8_video_write_pattern_tiles(audio, 0U, 0U, pixels, 1U) == MOJO8_ERR_INVALID_CONFIG);
    /* VRAM alone takes 32 KiB of patterns. */
    CHECK(audio_heap.bytes + 32768U < full_heap.bytes);
    CHECK(mojo8_state_size(audio) + 32768U < mojo8_state_size(full));

    /* Both play exactly the same. */
    start_sounds(full);
    start_sounds(audio);
    bool heard = false;
    for (int i = 0; i < 90; ++i) {
        static int16_t full_pcm[PCM_FRAMES * 2U];
        static int16_t audio_pcm[PCM_FRAMES * 2U];
        CHECK(mojo8_step_frame(full) == MOJO8_OK);
        CHECK(mojo8_step_frame(audio) == MOJO8_OK);
        CHECK(mojo8_audio_render(full, full_pcm, PCM_FRAMES) == MOJO8_OK);
        CHECK(mojo8_audio_render(audio, audio_pcm, PCM_FRAMES) == MOJO8_OK);
        CHECK(memcmp(full_pcm, audio_pcm, sizeof(full_pcm)) == 0);
        heard = heard || full_pcm[PCM_FRAMES] != 0;
        if (i == 2) {
            check_audio_status(full);
            check_audio_status(audio);
        }
    }
    CHECK(heard);
    mojo8_dmc_status_t dmc;
    CHECK(mojo8_audio_get_dmc_status(audio, 0U, &dmc) == MOJO8_OK);
    CHECK(!dmc.active && dmc.bytes_remaining == 0U && dmc.level == 64U);
    check_state_round_trip(full);
    check_state_round_trip(audio);

    if (failures == 0) {
        printf(
            "FES smoke test passed (MOJO-8 %s; full: %zu bytes, state %zu; audio-only: %zu bytes, "
            "state %zu)\n",
            mojo8_version_string(), full_heap.bytes, mojo8_state_size(full), audio_heap.bytes,
            mojo8_state_size(audio)
        );
    }
    mojo8_destroy(full);
    mojo8_destroy(audio);
    CHECK(full_heap.live_blocks == 0U && audio_heap.live_blocks == 0U);
    return failures == 0 ? 0 : 1;
}
