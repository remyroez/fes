/*
 * Drives nes_suite.fes headlessly through all eight tests of docs/spec.md section 9.1.
 *
 *     fes_test_nes_suite <nes_suite.fes>
 *
 * Text is read back from nametable 0, where a tile number is the ASCII code minus 32.
 */
#include "test_util.h"

enum { PALETTE = 0, GRID, SCROLL, SPRITES, RASTER, CHR, APU, INPUT, ITEMS };

#define PIXELS ((size_t)FES_SCREEN_WIDTH * FES_SCREEN_HEIGHT)
#define REPLAY_FRAMES 24U

static bytes_t cart;

/* ---- Driving ---- */

static void run(fes_console_t* c, uint32_t frames) {
    console_step(c, frames);
}

/* One frame with the buttons down, one without. */
static void press(fes_console_t* c, uint8_t buttons) {
    REQUIRE(fes_set_input(c, 0U, buttons) == FES_OK);
    run(c, 1U);
    REQUIRE(fes_set_input(c, 0U, 0U) == FES_OK);
    run(c, 1U);
}

static fes_console_t* boot(const void* save, size_t save_size) {
    fes_console_t* c = console_new(false);
    REQUIRE(fes_load_cartridge_with_save(c, cart.data, cart.size, save, save_size) == FES_OK);
    run(c, 2U);
    return c;
}

/* ---- Inspecting ---- */

static fes_debug_video_t video(const fes_console_t* c) {
    fes_debug_video_t v;
    REQUIRE(fes_debug_get_video(c, &v));
    return v;
}

static fes_debug_audio_t audio(const fes_console_t* c) {
    fes_debug_audio_t a;
    REQUIRE(fes_debug_get_audio(c, &a));
    return a;
}

/* Whether nametable 0 shows `expected` starting at tile (x, y). */
static bool shows(const fes_console_t* c, int x, int y, const char* expected) {
    const fes_debug_video_t v = video(c);
    for (size_t i = 0U; expected[i] != '\0'; ++i) {
        if (v.tiles[0][(size_t)y * 32U + (size_t)x + i] != (uint8_t)(expected[i] - 32)) {
            return false;
        }
    }
    return true;
}

static uint64_t hash_lines(const fes_console_t* c, size_t first, size_t count) {
    return hash_bytes(
        HASH_START,
        fes_get_framebuffer_indices(c) + first * FES_SCREEN_WIDTH,
        count * FES_SCREEN_WIDTH
    );
}

static uint64_t hash_frame(const fes_console_t* c) {
    return hash_lines(c, 0U, FES_SCREEN_HEIGHT);
}

/* Pixels that differ from the most frequent of the 64 colors. */
static size_t detail(const fes_console_t* c) {
    const uint8_t* fb = fes_get_framebuffer_indices(c);
    size_t counts[64] = {0};
    for (size_t i = 0U; i < PIXELS; ++i) {
        ++counts[fb[i] & 63U];
    }
    size_t most = 0U;
    for (size_t i = 0U; i < 64U; ++i) {
        most = counts[i] > most ? counts[i] : most;
    }
    return PIXELS - most;
}

/* Save, run, load, run again: every frame's picture and sound must repeat bit for bit. */
static void check_replay(fes_console_t* c) {
    const size_t size = fes_state_size(c);
    uint8_t* state = (uint8_t*)malloc(size);
    REQUIRE(state != NULL);
    REQUIRE(fes_state_save(c, state, size, NULL) == FES_OK);
    uint64_t first[REPLAY_FRAMES];
    for (size_t i = 0U; i < REPLAY_FRAMES; ++i) {
        run(c, 1U);
        first[i] = hash_output(c);
    }
    run(c, 7U);
    REQUIRE(fes_state_load(c, state, size) == FES_OK);
    for (size_t i = 0U; i < REPLAY_FRAMES; ++i) {
        run(c, 1U);
        CHECK(hash_output(c) == first[i]);
    }
    free(state);
}

static void check_no_failures(const fes_console_t* c) {
    for (size_t i = 0U; i < fes_debug_get_log_count(c); ++i) {
        const fes_debug_log_entry_t* entry = fes_debug_get_log(c, i);
        fprintf(stderr, "log: %s\n", entry->text);
        CHECK(strncmp(entry->text, "FAIL", 4U) != 0);
    }
}

/* ---- The eight tests. Each starts on the first frames of its screen. ---- */

static void test_palette(fes_console_t* c) {
    CHECK(shows(c, 2, 1, "PALETTE & BACKDROP"));
    const uint8_t* fb = fes_get_framebuffer_indices(c);
    bool seen[64] = {false};
    for (size_t i = 48U * FES_SCREEN_WIDTH; i < 176U * FES_SCREEN_WIDTH; ++i) {
        seen[fb[i] & 63U] = true;
    }
    for (int i = 0; i < 64; ++i) {
        CHECK(seen[i]);
    }
    /* Swatch i of band b is color b * 8 + i. */
    for (size_t band = 0U; band < 8U; ++band) {
        for (size_t i = 0U; i < 8U; ++i) {
            const size_t at = (48U + band * 16U + 8U) * FES_SCREEN_WIDTH + 64U + i * 16U + 8U;
            CHECK_INT(fb[at], band * 8U + i);
        }
    }
    /* Index 0 of the striped sprite and tile shows the backdrop. */
    CHECK_INT(fb[212U * FES_SCREEN_WIDTH + 22U], 0x0F);
    press(c, FES_BTN_A);
    CHECK_INT(video(c).backdrop, 0x01);
    CHECK_INT(fes_get_framebuffer_indices(c)[212U * FES_SCREEN_WIDTH + 22U], 0x01);
}

static void test_grid(fes_console_t* c) {
    CHECK(shows(c, 2, 1, "TILE & ATTRIBUTE GRID"));
    const fes_debug_video_t v = video(c);
    for (size_t by = 2U; by < 13U; ++by) {
        for (size_t bx = 0U; bx < 16U; ++bx) {
            CHECK_INT(v.attributes[0][by * 16U + bx], (bx + by) % 4U);
        }
    }
    const uint64_t checker = hash_frame(c);
    press(c, FES_BTN_A);
    CHECK(shows(c, 9, 2, "COLUMNS"));
    const uint64_t columns = hash_frame(c);
    CHECK(columns != checker);
    press(c, FES_BTN_RIGHT);
    CHECK(shows(c, 17, 2, "8X8 TILES"));
    CHECK(hash_frame(c) != columns);
}

static void test_scroll(fes_console_t* c) {
    CHECK(shows(c, 10, 1, "VERTICAL"));
    REQUIRE(fes_set_input(c, 0U, FES_BTN_RIGHT | FES_BTN_DOWN) == FES_OK);
    run(c, 60U);
    REQUIRE(fes_set_input(c, 0U, 0U) == FES_OK);
    run(c, 1U);
    CHECK_INT(video(c).splits[0].scroll_x, 120);
    CHECK_INT(video(c).splits[0].scroll_y, 120);
    const uint64_t vertical = hash_frame(c);
    const uint64_t hud = hash_lines(c, 0U, 8U);
    press(c, FES_BTN_A);
    CHECK_INT(video(c).mirroring, FES_MIRROR_SINGLE);
    const uint64_t single = hash_frame(c);
    press(c, FES_BTN_A);
    CHECK_INT(video(c).mirroring, FES_MIRROR_HORIZONTAL);
    const uint64_t horizontal = hash_frame(c);
    CHECK(vertical != single && single != horizontal && horizontal != vertical);
    CHECK(hash_lines(c, 0U, 8U) == hud); /* The HUD does not scroll. */

    REQUIRE(fes_set_input(c, 0U, FES_BTN_LEFT | FES_BTN_UP) == FES_OK);
    run(c, 61U);
    REQUIRE(fes_set_input(c, 0U, 0U) == FES_OK);
    run(c, 1U);
    CHECK_INT(video(c).splits[0].scroll_x, 510);
    CHECK_INT(video(c).splits[0].scroll_y, 478);

    press(c, FES_BTN_SELECT);
    const uint64_t before = hash_frame(c);
    run(c, 9U);
    CHECK(shows(c, 19, 2, "ON"));
    CHECK(hash_frame(c) != before);
}

static size_t visible_sprites(const fes_console_t* c) {
    const fes_debug_video_t v = video(c);
    size_t count = 0U;
    for (size_t i = 0U; i < FES_SPRITE_COUNT; ++i) {
        count += v.sprites[i].y != FES_SPRITE_HIDDEN_Y ? 1U : 0U;
    }
    return count;
}

static void test_sprites(fes_console_t* c) {
    CHECK_INT(visible_sprites(c), 64);
    CHECK(video(c).status & FES_VIDEO_STATUS_SPRITE_OVERFLOW);
    CHECK(shows(c, 12, 3, "YES"));
    CHECK_INT(video(c).sprites[10].flags, FES_SPRITE_FLIP_H);
    CHECK_INT(video(c).sprites[11].flags, FES_SPRITE_FLIP_V);
    CHECK_INT(video(c).sprites[13].flags, FES_SPRITE_BEHIND_BG);

    /* The ninth sprite of the row, at x = 192, is dropped. */
    const uint8_t* fb = fes_get_framebuffer_indices(c);
    CHECK(fb[208U * FES_SCREEN_WIDTH + 172U] != 0x0F);
    CHECK_INT(fb[208U * FES_SCREEN_WIDTH + 192U], 0x0F);

    /* Where the BG stripes are opaque, the sprite behind them is hidden; the other one is not. */
    CHECK_INT(fb[64U * FES_SCREEN_WIDTH + 164U], 0x2A);
    CHECK_INT(fb[64U * FES_SCREEN_WIDTH + 168U], 0x30); /* A transparent stripe: it shows. */
    CHECK_INT(fb[64U * FES_SCREEN_WIDTH + 204U], 0x30);

    const uint64_t small = hash_frame(c);
    press(c, FES_BTN_A);
    run(c, 1U);
    CHECK(video(c).tall_sprites);
    CHECK(shows(c, 7, 2, "8X16"));
    CHECK(hash_frame(c) != small);

    press(c, FES_BTN_RIGHT);
    run(c, 1U);
    CHECK_INT(visible_sprites(c), 63);
    CHECK_INT(video(c).status & FES_VIDEO_STATUS_SPRITE_OVERFLOW, 0);
    CHECK(shows(c, 12, 3, "NO "));
    press(c, FES_BTN_LEFT);
    run(c, 1U);
    CHECK(video(c).status & FES_VIDEO_STATUS_SPRITE_OVERFLOW);
}

/* The status bar stands still while the field below it moves. */
static void check_split_screen(fes_console_t* c) {
    run(c, 3U);
    const uint64_t hud = hash_lines(c, 0U, 32U);
    const uint64_t field = hash_lines(c, 32U, FES_SCREEN_HEIGHT - 32U);
    run(c, 3U);
    CHECK(hash_lines(c, 0U, 32U) == hud);
    CHECK(hash_lines(c, 32U, FES_SCREEN_HEIGHT - 32U) != field);
}

static void test_raster(fes_console_t* c) {
    run(c, 2U);
    CHECK(video(c).status & FES_VIDEO_STATUS_SPRITE0_HIT);
    CHECK(shows(c, 7, 1, "YES"));
    CHECK(shows(c, 13, 1, "008")); /* Reported by fes_on_sprite0_hit(). */
    CHECK(shows(c, 19, 1, "031"));
    check_split_screen(c);
    const uint64_t callback = hash_frame(c);

    press(c, FES_BTN_RIGHT); /* The same picture through fes_raster_set_split(). */
    CHECK(shows(c, 2, 2, "METHOD: SPLIT"));
    CHECK(video(c).splits[0].active);
    check_split_screen(c);
    CHECK(video(c).status & FES_VIDEO_STATUS_SPRITE0_HIT);
    CHECK(hash_frame(c) != callback);

    press(c, FES_BTN_A);
    CHECK(shows(c, 8, 0, "PARALLAX"));
    for (size_t i = 0U; i < FES_RASTER_SPLIT_COUNT; ++i) {
        CHECK(video(c).splits[i].active);
    }
    check_split_screen(c);
    const uint64_t parallax = hash_frame(c);

    press(c, FES_BTN_A);
    CHECK(shows(c, 8, 0, "WAVE"));
    CHECK(!video(c).splits[0].active);
    check_split_screen(c);
    CHECK(hash_frame(c) != parallax);
}

static void test_chr(fes_console_t* c) {
    bool banks[4] = {false};
    uint64_t hashes[4] = {0};
    for (int i = 0; i < 40; ++i) {
        run(c, 1U);
        const uint32_t bank = video(c).chr_slots[2];
        REQUIRE(bank >= 12U && bank <= 15U);
        banks[bank - 12U] = true;
        hashes[bank - 12U] = hash_lines(c, 64U, 96U);
    }
    for (int i = 0; i < 4; ++i) {
        CHECK(banks[i]);
        CHECK(hashes[i] != hashes[(i + 1) % 4]);
    }

    press(c, FES_BTN_SELECT); /* Pause, so that only the 4 KiB switch changes the picture. */
    const uint64_t set_a = hash_frame(c);
    CHECK_INT(video(c).chr_slots[0], 0);
    press(c, FES_BTN_A);
    CHECK_INT(video(c).chr_slots[0], 8);
    CHECK_INT(video(c).chr_slots[1], 9);
    CHECK_INT(video(c).chr_slots[3], 11);
    CHECK(hash_frame(c) != set_a);
    press(c, FES_BTN_A);
    CHECK(hash_frame(c) == set_a);
    press(c, FES_BTN_SELECT);
}

static void apu_row(fes_console_t* c, int* row, int target) {
    while (*row != target) {
        press(c, FES_BTN_DOWN);
        *row = (*row + 1) % 8;
    }
}

/* Plays one row with every option, checking the owner of its channel and the sound. */
static void check_direct(fes_console_t* c, int channel, int options) {
    for (int option = 0; option < options; ++option) {
        press(c, FES_BTN_SELECT);
        run(c, 30U);
        press(c, FES_BTN_A);
        CHECK_INT(audio(c).channels[channel].owner, FES_APU_OWNER_DIRECT);
        CHECK(pcm_swing(c) > 0);
        press(c, FES_BTN_RIGHT);
    }
}

static void test_apu(fes_console_t* c) {
    CHECK(shows(c, 2, 1, "APU & SOUND DRIVER"));
    int row = 0;
    static const int channels[5] = {
        FES_APU_PULSE1, FES_APU_PULSE2, FES_APU_PULSE1, FES_APU_TRIANGLE, FES_APU_NOISE};
    static const int options[5] = {4, 3, 3, 3, 2};
    for (int i = 0; i < 5; ++i) {
        apu_row(c, &row, i);
        check_direct(c, channels[i], options[i]);
    }
    CHECK_INT(audio(c).channels[FES_APU_NOISE].duty, 1); /* The last option was short mode. */

    /* DMC: once with the completion callback, then looping. */
    apu_row(c, &row, 5);
    press(c, FES_BTN_SELECT);
    run(c, 2U);
    press(c, FES_BTN_A);
    CHECK(audio(c).dmc_active);
    CHECK(shows(c, 13, 22, "1"));
    CHECK(pcm_swing(c) > 0);
    run(c, 30U);
    CHECK(!audio(c).dmc_active);
    CHECK(shows(c, 23, 22, "01"));
    press(c, FES_BTN_RIGHT);
    press(c, FES_BTN_A);
    run(c, 30U);
    CHECK(audio(c).dmc_active);
    CHECK(shows(c, 23, 22, "01")); /* A looping sample never finishes. */
    press(c, FES_BTN_SELECT);
    CHECK(!audio(c).dmc_active);

    /* The sound driver: a song, then an effect that borrows pulse 1 from it. */
    apu_row(c, &row, 7);
    press(c, FES_BTN_A);
    CHECK(audio(c).bgm_playing);
    CHECK_INT(audio(c).channels[FES_APU_PULSE1].owner, FES_APU_OWNER_BGM);
    CHECK_INT(audio(c).channels[FES_APU_PULSE2].owner, FES_APU_OWNER_BGM);
    CHECK_INT(audio(c).channels[FES_APU_TRIANGLE].owner, FES_APU_OWNER_BGM);
    CHECK(pcm_swing(c) > 0);
    apu_row(c, &row, 6);
    press(c, FES_BTN_A);
    CHECK_INT(audio(c).sfx_active_count, 1);
    CHECK_INT(audio(c).channels[FES_APU_PULSE1].owner, FES_APU_OWNER_SFX);
    CHECK_INT(audio(c).channels[FES_APU_PULSE2].owner, FES_APU_OWNER_BGM);
    check_replay(c); /* In the middle of the song and the effect. */
    run(c, 30U);
    CHECK_INT(audio(c).sfx_active_count, 0);
    CHECK_INT(audio(c).channels[FES_APU_PULSE1].owner, FES_APU_OWNER_BGM);
    press(c, FES_BTN_RIGHT); /* The crash effect. */
    press(c, FES_BTN_A);
    CHECK_INT(audio(c).channels[FES_APU_NOISE].owner, FES_APU_OWNER_SFX);

    apu_row(c, &row, 7);
    press(c, FES_BTN_RIGHT);
    press(c, FES_BTN_A);
    CHECK(audio(c).bgm_paused);
    press(c, FES_BTN_RIGHT);
    press(c, FES_BTN_A);
    CHECK(!audio(c).bgm_playing);
}

static void check_buttons(fes_console_t* c, uint32_t player, uint8_t buttons) {
    REQUIRE(fes_set_input(c, player, buttons) == FES_OK);
    run(c, 1U);
    for (int bit = 0; bit < 8; ++bit) {
        CHECK(shows(c, 6 + bit * 3, 6 + (int)player * 2, (buttons >> bit) & 1 ? "*" : "."));
    }
    REQUIRE(fes_set_input(c, player, 0U) == FES_OK);
    run(c, 1U);
}

static void test_input(fes_console_t* c) {
    CHECK(shows(c, 2, 1, "INPUT, SRAM & STATE"));
    for (uint32_t player = 0U; player < 2U; ++player) {
        for (int bit = 0; bit < 8; ++bit) {
            check_buttons(c, player, (uint8_t)(1U << bit));
            CHECK(shows(c, 2, 1, "INPUT, SRAM & STATE")); /* No single button leaves. */
        }
    }
    check_buttons(c, 1U, 0xFFU);

    press(c, FES_BTN_LEFT);
    CHECK(shows(c, 8, 12, "EMPTY"));
    fes_save_clear_dirty(c);
    (void)fes_save_take_commit_request(c);
    press(c, FES_BTN_A);
    press(c, FES_BTN_A);
    CHECK(fes_save_is_dirty(c));
    CHECK(fes_save_take_commit_request(c));
    CHECK(shows(c, 8, 12, "OK"));
    CHECK(shows(c, 14, 11, "00002"));
    press(c, FES_BTN_B);
    CHECK(shows(c, 14, 11, "00002"));

    /* The save data survives a restart. */
    size_t size = 0U;
    const uint8_t* data = fes_save_data(c, &size);
    REQUIRE(size == 256U);
    fes_console_t* next = boot(data, size);
    press(next, FES_BTN_UP); /* Wraps to the last menu item. */
    press(next, FES_BTN_A);
    CHECK(shows(next, 8, 12, "OK"));
    CHECK(shows(next, 14, 11, "00002"));
    check_no_failures(next);
    fes_destroy(next);

    /* The frame counter and PRNG shown on screen come back with the state. */
    const uint64_t before = hash_frame(c);
    run(c, 1U);
    CHECK(hash_frame(c) != before);
}

static void test_suite(void) {
    typedef void (*test_fn)(fes_console_t*);
    static const test_fn tests[ITEMS] = {test_palette, test_grid, test_scroll, test_sprites,
                                         test_raster,  test_chr,  test_apu,    test_input};
    fes_console_t* c = boot(NULL, 0U);
    REQUIRE(fes_get_cart_info(c) != NULL);
    CHECK(strcmp(fes_get_cart_info(c)->id, "org.fes.nes-suite") == 0);
    CHECK_INT(fes_get_cart_info(c)->save_bytes, 256);
    CHECK(shows(c, 9, 3, "FES NES SUITE"));
    CHECK(detail(c) > 1000U);
    const uint64_t menu = hash_frame(c);

    /* Select and Up move the cursor too. */
    press(c, FES_BTN_SELECT);
    CHECK(shows(c, 3, 9, ">"));
    press(c, FES_BTN_UP);
    CHECK(hash_frame(c) == menu);

    uint64_t screens[ITEMS + 1];
    screens[ITEMS] = menu;
    for (int item = 0; item < ITEMS; ++item) {
        if (item > 0) {
            press(c, FES_BTN_DOWN);
        }
        CHECK(shows(c, 3, 7 + item * 2, ">"));
        press(c, item % 2 == 0 ? FES_BTN_A : FES_BTN_START);
        run(c, 2U);
        CHECK(detail(c) > 1000U);
        screens[item] = hash_frame(c);
        for (int other = 0; other < item; ++other) {
            CHECK(screens[item] != screens[other]);
        }
        CHECK(screens[item] != screens[ITEMS]);

        check_replay(c);
        tests[item](c);
        check_replay(c);
        CHECK(!fes_is_faulted(c));

        press(c, item == INPUT ? FES_BTN_SELECT | FES_BTN_START
                               : item % 2 == 0 ? FES_BTN_B : FES_BTN_START);
        REQUIRE(shows(c, 9, 3, "FES NES SUITE"));
        run(c, 2U);
        const fes_debug_audio_t a = audio(c);
        CHECK(!a.bgm_playing && !a.dmc_active && a.sfx_active_count == 0U);
        printf("     item %d visited\n", item + 1);
    }
    check_no_failures(c);
    fes_destroy(c);
}

int main(int argc, char** argv) {
    REQUIRE(argc == 2);
    cart = read_file(argv[1]);
    RUN(test_suite);
    bytes_free(&cart);
    return test_finish();
}
