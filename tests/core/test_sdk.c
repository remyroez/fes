/* sdk/c/fes.h: constants agree with the host, and its helpers do what they say. */

#include "sdk_values.h"
#include "test_util.h"

#define SAME(name) {#name, (long)(name)}
#define RENAMED(sdk, host) {#sdk, (long)(host)}

static const sdk_value_t host_values[] = {
    SAME(FES_OK),
    SAME(FES_ERR_INVALID_ARG),
    SAME(FES_ERR_OUT_OF_RANGE),
    SAME(FES_ERR_FAULT),
    SAME(FES_ERR_LIMIT),
    SAME(FES_ERR_DENIED),
    SAME(FES_ERR_BAD_CONTEXT),
    SAME(FES_ERR_OUT_OF_MEMORY),
    SAME(FES_ERR_BAD_FORMAT),
    SAME(FES_ERR_UNSUPPORTED),
    SAME(FES_SCREEN_WIDTH),
    SAME(FES_SCREEN_HEIGHT),
    SAME(FES_NAMETABLE_COLS),
    SAME(FES_NAMETABLE_ROWS),
    SAME(FES_NAMETABLE_TILES),
    SAME(FES_ATTRIBUTE_COLS),
    SAME(FES_ATTRIBUTE_ROWS),
    SAME(FES_ATTRIBUTE_BLOCKS),
    SAME(FES_SPRITE_COUNT),
    SAME(FES_CHR_BANK_TILES),
    SAME(FES_CHR_BANK_BYTES),
    SAME(FES_CHR_BANK_COUNT),
    SAME(FES_RASTER_SPLIT_COUNT),
    SAME(FES_DMC_MEMORY_BYTES),
    SAME(FES_BTN_A),
    SAME(FES_BTN_B),
    SAME(FES_BTN_SELECT),
    SAME(FES_BTN_START),
    SAME(FES_BTN_UP),
    SAME(FES_BTN_DOWN),
    SAME(FES_BTN_LEFT),
    SAME(FES_BTN_RIGHT),
    RENAMED(FES_MASK_SHOW_BG, FES_VIDEO_SHOW_BG),
    RENAMED(FES_MASK_SHOW_SPRITES, FES_VIDEO_SHOW_SPRITES),
    RENAMED(FES_MASK_CLIP_BG_LEFT, FES_VIDEO_CLIP_BG_LEFT),
    RENAMED(FES_MASK_CLIP_SPRITES_LEFT, FES_VIDEO_CLIP_SPRITES_LEFT),
    RENAMED(FES_STATUS_SPRITE0_HIT, FES_VIDEO_STATUS_SPRITE0_HIT),
    RENAMED(FES_STATUS_SPRITE_OVERFLOW, FES_VIDEO_STATUS_SPRITE_OVERFLOW),
    SAME(FES_MIRROR_HORIZONTAL),
    SAME(FES_MIRROR_VERTICAL),
    SAME(FES_MIRROR_SINGLE),
    RENAMED(FES_SPR_BEHIND_BG, FES_SPRITE_BEHIND_BG),
    RENAMED(FES_SPR_FLIP_H, FES_SPRITE_FLIP_H),
    RENAMED(FES_SPR_FLIP_V, FES_SPRITE_FLIP_V),
    SAME(FES_APU_PULSE1),
    SAME(FES_APU_PULSE2),
    SAME(FES_APU_TRIANGLE),
    SAME(FES_APU_NOISE),
    SAME(FES_APU_DMC),
};

static void test_constants(void) {
    REQUIRE(sdk_value_count == sizeof(host_values) / sizeof(host_values[0]));
    for (size_t i = 0U; i < sdk_value_count; ++i) {
        if (strcmp(sdk_values[i].name, host_values[i].name) != 0 ||
            sdk_values[i].value != host_values[i].value) {
            fprintf(stderr, "%s is %ld\n", sdk_values[i].name, sdk_values[i].value);
            CHECK(false);
        }
    }
}

/* What check_rectangles() of sdk_check.c should leave in the nametables. */
static void check_rectangles(const fes_console_t* console) {
    static uint8_t tiles[FES_NAMETABLE_COUNT][FES_NAMETABLE_TILES];
    static uint8_t attributes[FES_NAMETABLE_COUNT][FES_ATTRIBUTE_BLOCKS];
    for (size_t i = 0U; i < 3U; ++i) {
        tiles[0][5U * FES_NAMETABLE_COLS + 4U + i] = (uint8_t)(1U + i);
        tiles[0][6U * FES_NAMETABLE_COLS + 4U + i] = (uint8_t)(4U + i);
        tiles[1][i] = 0x55U;
        tiles[1][FES_NAMETABLE_COLS + i] = 0x55U;
    }
    for (size_t i = 0U; i < 2U; ++i) {
        tiles[1][28U * FES_NAMETABLE_COLS + 30U + i] = (uint8_t)(7U + i);
        tiles[1][29U * FES_NAMETABLE_COLS + 30U + i] = (uint8_t)(9U + i);
    }
    tiles[0][FES_NAMETABLE_TILES - 1U] = 0xFFU;
    attributes[0][13U * FES_ATTRIBUTE_COLS + 14U] = 1U;
    attributes[0][13U * FES_ATTRIBUTE_COLS + 15U] = 2U;
    attributes[0][14U * FES_ATTRIBUTE_COLS + 14U] = 3U;
    attributes[0][14U * FES_ATTRIBUTE_COLS + 15U] = 1U;
    attributes[1][0] = 1U;
    attributes[1][1] = 2U;

    static fes_debug_video_t video;
    REQUIRE(fes_debug_get_video(console, &video));
    CHECK(memcmp(video.tiles, tiles, sizeof(tiles)) == 0);
    CHECK(memcmp(video.attributes, attributes, sizeof(attributes)) == 0);
    CHECK_INT(video.backdrop, 0x21);
}

/* tests/core/carts/sdk_check.c verifies itself and logs what is wrong. */
static void test_cartridge(const char* path) {
    bytes_t module = read_file(path);
    fes_console_t* console = console_new(false);
    if (fes_load_cartridge(console, module.data, module.size) != FES_OK) {
        fprintf(stderr, "load failed: %s\n", fes_get_last_error(console));
        exit(1);
    }
    const fes_cart_info_t* info = fes_get_cart_info(console);
    CHECK(info->has_meta);
    CHECK(strcmp(info->key, "fes.test.sdk") == 0);
    CHECK(strcmp(info->title, "SDK \"check\"") == 0);
    CHECK_INT(fes_set_input(console, 0U, FES_BTN_A | FES_BTN_LEFT), FES_OK);
    console_step(console, 1U);
    check_rectangles(console);
    fes_debug_audio_t audio;
    CHECK(fes_debug_get_audio(console, &audio));
    CHECK_INT(audio.channels[FES_APU_PULSE1].vol_env, 0x1C);
    CHECK_INT(audio.channels[FES_APU_PULSE1].period, fes_pulse_note_period(69U));
    CHECK_INT(audio.channels[FES_APU_PULSE2].vol_env, 0x23);
    CHECK_INT(audio.channels[FES_APU_PULSE2].sweep, 0xAA);
    CHECK_INT(audio.channels[FES_APU_PULSE2].length, 0x150);
    CHECK_INT(audio.channels[FES_APU_TRIANGLE].linear, 0x114);
    CHECK_INT(audio.channels[FES_APU_NOISE].duty, 1);
    CHECK(pcm_swing(console) > 1000);
    const size_t count = fes_debug_get_log_count(console);
    CHECK(count > 0U && strcmp(fes_debug_get_log(console, count - 1U)->text, "done") == 0);
    for (size_t i = 0U; i + 1U < count; ++i) {
        fprintf(stderr, "cartridge: %s\n", fes_debug_get_log(console, i)->text);
        CHECK(false);
    }
    fes_destroy(console);
    bytes_free(&module);
}

int main(int argc, char** argv) {
    RUN(test_constants);
    if (argc > 1) {
        test_cartridge(argv[1]);
    }
    return test_finish();
}
