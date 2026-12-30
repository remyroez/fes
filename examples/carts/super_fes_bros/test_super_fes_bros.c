#include "test_util.h"

#define RUN_RIGHT (FES_BTN_RIGHT | FES_BTN_B)

static fes_debug_video_t video(fes_console_t* c) {
    fes_debug_video_t result;
    REQUIRE(fes_debug_get_video(c, &result));
    return result;
}
static fes_debug_audio_t audio(fes_console_t* c) {
    fes_debug_audio_t result;
    REQUIRE(fes_debug_get_audio(c, &result));
    return result;
}
static void run(fes_console_t* c, uint8_t keys, uint32_t frames) {
    REQUIRE(fes_set_input(c, 0, keys) == FES_OK);
    console_step(c, frames);
    if (fes_debug_get_log_count(c)) {
        fprintf(stderr, "%s\n", fes_debug_get_log(c, 0)->text);
        REQUIRE(false);
    }
}
static bool shows(fes_console_t* c, int x, int y, const char* s) {
    fes_debug_video_t v = video(c);
    while (*s) {
        if (v.tiles[0][y * 32 + x] != *s - 32) return false;
        ++x;
        ++s;
    }
    return true;
}
static fes_console_t* boot(bytes_t cart, const uint8_t* save) {
    fes_console_t* c = console_new(false);
    REQUIRE(fes_load_cartridge_with_save(c, cart.data, cart.size, save, save ? 256 : 0) == FES_OK);
    run(c, 0, 1);
    return c;
}

static void package(bytes_t cart, fes_cart_format_t format, uint64_t hashes[3]) {
    fes_console_t* c = boot(cart, NULL);
    const fes_cart_info_t* info = fes_get_cart_info(c);
    CHECK(info && info->format == format && info->has_meta);
    REQUIRE(info != NULL);
    CHECK(strcmp(info->key, "org.fes.super-fes-bros") == 0);
    CHECK(strcmp(info->title, "Super FES Bros.") == 0);
    CHECK(strcmp(info->author, "FES Team") == 0);
    CHECK(strcmp(info->version, "0.1.0") == 0);
    CHECK_INT(info->save_bytes, 256);
    REQUIRE(shows(c, 10, 15, "PRESS START"));
    const uint8_t* fb = fes_get_framebuffer_indices(c);
    int detail = 0;
    for (int i = 40 * 256; i < 96 * 256; ++i)
        detail += fb[i] != fb[0];
    CHECK(detail > 1000);
    hashes[0] = hash_output(c);
    run(c, FES_BTN_START, 1);
    REQUIRE(shows(c, 16, 1, "1-1"));
    hashes[1] = hash_output(c);
    CHECK(hashes[1] != hashes[0]);
    run(c, RUN_RIGHT, 36);
    hashes[2] = hash_output(c);
    fes_destroy(c);
}

static void replay(fes_console_t* c) {
    typedef struct {
        uint8_t pixels[FES_SCREEN_WIDTH * FES_SCREEN_HEIGHT];
        int16_t pcm[FES_AUDIO_FRAMES_PER_STEP * FES_AUDIO_OUTPUT_CHANNELS];
    } Frame;
    Frame* first = malloc(30 * sizeof *first);
    size_t size = fes_state_size(c);
    void* state = malloc(size);
    REQUIRE(state && first);
    REQUIRE(fes_state_save(c, state, size, NULL) == FES_OK);
    for (int pass = 0; pass < 2; ++pass) {
        if (pass) REQUIRE(fes_state_load(c, state, size) == FES_OK);
        for (int i = 0; i < 30; ++i) {
            run(c, i < 22 ? RUN_RIGHT | FES_BTN_A : RUN_RIGHT, 1);
            const uint8_t* fb = fes_get_framebuffer_indices(c);
            size_t frames;
            const int16_t* pcm = fes_get_audio_pcm(c, &frames);
            REQUIRE(frames == FES_AUDIO_FRAMES_PER_STEP);
            if (!pass) {
                memcpy(first[i].pixels, fb, sizeof first[i].pixels);
                memcpy(first[i].pcm, pcm, sizeof first[i].pcm);
            } else {
                CHECK(memcmp(first[i].pixels, fb, sizeof first[i].pixels) == 0);
                CHECK(memcmp(first[i].pcm, pcm, sizeof first[i].pcm) == 0);
            }
        }
    }
    free(state);
    free(first);
}

static void rendering(bytes_t cart) {
    fes_console_t* c = boot(cart, NULL);
    run(c, FES_BTN_START, 1);
    fes_debug_video_t v = video(c);
    CHECK_INT(v.mask, FES_VIDEO_SHOW_BG | FES_VIDEO_SHOW_SPRITES | FES_VIDEO_CLIP_BG_LEFT |
                          FES_VIDEO_CLIP_SPRITES_LEFT);
    CHECK(v.splits[0].active && v.splits[0].scanline == 32 && v.scroll_x == 0);
    CHECK(audio(c).bgm_playing && audio(c).channels[0].owner == FES_APU_OWNER_BGM);
    CHECK(pcm_swing(c) > 0);
    const uint8_t* fb = fes_get_framebuffer_indices(c);
    for (int y = 0; y < 240; ++y)
        for (int x = 0; x < 8; ++x)
            REQUIRE(fb[y * 256 + x] == v.backdrop);
    for (int y = 0; y < 32; ++y)
        for (int x = 8; x < 256; ++x)
            REQUIRE(fb[y * 256 + x] != v.backdrop);

    uint64_t original = hash_bytes(HASH_START, fb + 144 * 256, 16 * 256);
    run(c, 0, 8);
    CHECK(video(c).chr_slots[2] != v.chr_slots[2]);
    CHECK(hash_bytes(HASH_START, fes_get_framebuffer_indices(c) + 144 * 256, 16 * 256) != original);
    run(c, 0, 24);
    CHECK(video(c).chr_slots[2] == v.chr_slots[2]);
    CHECK(hash_bytes(HASH_START, fes_get_framebuffer_indices(c) + 144 * 256, 16 * 256) == original);
    run(c, RUN_RIGHT, 30);
    v = video(c);
    uint8_t before[256 * 240];
    memcpy(before, fes_get_framebuffer_indices(c), sizeof before);
    run(c, RUN_RIGHT, 6);
    int delta = video(c).splits[0].scroll_x - v.splits[0].scroll_x;
    REQUIRE(delta > 0 && delta < 32);
    fb = fes_get_framebuffer_indices(c);
    CHECK(memcmp(before, fb, 32 * 256) == 0);
    /* Compare actual ground pixels with a shifted reference, not just registers. */
    CHECK(memcmp(before + 208 * 256, fb + 208 * 256, 32 * 256) != 0);
    for (int y = 208; y < 240; ++y)
        CHECK(memcmp(before + y * 256 + 8 + delta, fb + y * 256 + 8, (size_t)(248 - delta)) == 0);
    run(c, FES_BTN_START, 1);
    CHECK(audio(c).bgm_paused && shows(c, 25, 2, "PAUSE"));
    memcpy(before, fes_get_framebuffer_indices(c), sizeof before);
    run(c, RUN_RIGHT, 10);
    CHECK(memcmp(before, fes_get_framebuffer_indices(c), sizeof before) == 0);
    run(c, FES_BTN_START, 1);
    run(c, RUN_RIGHT, 16);
    CHECK(shows(c, 10, 1, "02") && shows(c, 2, 1, "000200"));
    replay(c);
    CHECK(video(c).sprites[0].y < 160);
    CHECK(audio(c).channels[0].owner == FES_APU_OWNER_BGM);
    fes_destroy(c);
}

static void blocks(bytes_t cart) {
    fes_console_t* c = boot(cart, NULL);
    run(c, FES_BTN_START, 1);
    run(c, RUN_RIGHT, 34);
    run(c, 0, 12);
    int tile = video(c).tiles[0][18 * 32 + 16];
    run(c, FES_BTN_A, 2);
    CHECK(video(c).sprites[0].y < 192);
    CHECK(audio(c).channels[0].owner == FES_APU_OWNER_SFX && pcm_swing(c) > 0);
    run(c, FES_BTN_A, 12);
    CHECK(video(c).tiles[0][18 * 32 + 16] != tile);
    CHECK(shows(c, 10, 1, "01") && shows(c, 2, 1, "000100"));
    run(c, 0, 16);
    CHECK(audio(c).channels[0].owner == FES_APU_OWNER_BGM);
    fes_destroy(c);
}

static void power_up(bytes_t cart) {
    fes_console_t* c = boot(cart, NULL);
    run(c, FES_BTN_START, 1);
    run(c, RUN_RIGHT, 23);
    run(c, 0, 12);
    run(c, FES_BTN_A, 16);
    CHECK(video(c).sprites[8].tile == 24);
    run(c, 0, 34);
    run(c, RUN_RIGHT, 28);
    CHECK(shows(c, 25, 2, "WINGS"));
    CHECK(video(c).sprites[4].y + 8 == video(c).sprites[0].y);
    run(c, RUN_RIGHT, 25);
    CHECK(!shows(c, 25, 2, "WINGS"));
    CHECK(shows(c, 28, 1, "03"));
    fes_destroy(c);
}

static void stomp(bytes_t cart) {
    fes_console_t* c = boot(cart, NULL);
    run(c, FES_BTN_START, 1);
    run(c, RUN_RIGHT, 48);
    run(c, RUN_RIGHT | FES_BTN_A, 1);
    run(c, RUN_RIGHT, 22);
    CHECK(shows(c, 2, 1, "000400"));
    CHECK(shows(c, 28, 1, "03"));
    fes_destroy(c);
}

/* Frame numbers for 25-frame jumps, with Right+B held from spawn. */
static const int jumps[3][10] = {{50, 103, 179, 232, 306, 348, 418, 459},
                                 {68, 132, 176, 219, 309, 352, 441},
                                 {53, 106, 147, 197, 242, 335, 378, 430}};
static void campaign(bytes_t cart) {
    fes_console_t* c = boot(cart, NULL);
    run(c, FES_BTN_START, 1);
    const char* world[] = {"1-1", "1-2", "1-3"};
    fes_debug_video_t prev = video(c);
    for (int s = 0; s < 3; ++s) {
        fes_debug_video_t start = video(c);
        CHECK(shows(c, 16, 1, world[s]) && shows(c, 20, 2, world[s]));
        CHECK(audio(c).bgm_playing && audio(c).bgm_song == (uint32_t)s);
        if (s) {
            CHECK(start.chr_slots[1] != prev.chr_slots[1]);
            CHECK(start.backdrop != prev.backdrop);
            CHECK(memcmp(start.bg_palettes, prev.bg_palettes, sizeof start.bg_palettes) != 0);
        }
        prev = start;
        int rides = 0;
        for (int frame = 1; frame <= 560 && !shows(c, 25, 2, "CLEAR"); ++frame) {
            uint8_t keys = RUN_RIGHT;
            for (int j = 0; j < 10; ++j)
                if (jumps[s][j] && frame >= jumps[s][j] && frame < jumps[s][j] + 25)
                    keys |= FES_BTN_A;
            run(c, keys, 1);
            fes_debug_video_t v = video(c);
            REQUIRE(!(v.status & FES_VIDEO_STATUS_SPRITE_OVERFLOW));
            if (s == 2 && v.sprites[4].tile == 32 && v.sprites[0].y + 16 == v.sprites[4].y) ++rides;
        }
        REQUIRE(shows(c, 25, 2, "CLEAR"));
        if (s == 2) CHECK(rides >= 2);
        if (s == 2) CHECK(!shows(c, 28, 1, "03")); /* 20 coins earned a life. */
        CHECK(audio(c).bgm_song == 3 && pcm_swing(c) > 0);
        CHECK(fes_save_is_dirty(c) && fes_save_take_commit_request(c));
        fes_save_clear_dirty(c);
        run(c, 0, 90);
    }
    CHECK(shows(c, 10, 15, "ALL CLEAR!!"));
    CHECK(shows(c, 24, 18, "ALL"));
    uint8_t digits[6];
    memcpy(digits, &video(c).tiles[0][18 * 32 + 12], 6);
    CHECK(!shows(c, 12, 18, "000000"));
    size_t size;
    uint8_t* sram = fes_save_data(c, &size);
    REQUIRE(size == 256);
    uint8_t save[256];
    memcpy(save, sram, 256);
    run(c, FES_BTN_START, 1);
    CHECK(shows(c, 16, 1, "1-1") && shows(c, 28, 1, "03"));
    fes_destroy(c);

    c = boot(cart, save);
    CHECK(shows(c, 10, 15, "PRESS START") && shows(c, 24, 18, "ALL"));
    CHECK(memcmp(digits, &video(c).tiles[0][18 * 32 + 12], 6) == 0);
    run(c, FES_BTN_START, 1);
    CHECK(memcmp(digits, &video(c).tiles[0][2 * 32 + 5], 6) == 0);
    CHECK(shows(c, 20, 2, "ALL"));
    fes_destroy(c);
    save[4] ^= 1;
    c = boot(cart, save);
    CHECK(shows(c, 12, 18, "000000") && shows(c, 24, 18, "---"));
    fes_destroy(c);
}

static void game_over(bytes_t cart) {
    fes_console_t* c = boot(cart, NULL);
    run(c, FES_BTN_START, 1);
    for (int life = 0; life < 3; ++life) {
        for (int i = 0; i < 90 && !shows(c, 25, 2, "MISS"); ++i)
            run(c, RUN_RIGHT, 1);
        REQUIRE(shows(c, 25, 2, "MISS"));
        run(c, 0, 50);
    }
    CHECK(shows(c, 11, 15, "GAME OVER"));
    run(c, 0, 150);
    CHECK(shows(c, 10, 15, "PRESS START"));
    fes_destroy(c);
}

int main(int argc, char** argv) {
    REQUIRE(argc == 2 || argc == 3);
    bytes_t cart = read_file(argv[1]);
    uint64_t raw[3], packed[3];
    package(cart, FES_CART_FORMAT_WASM, raw);
    if (argc == 3) {
        bytes_t png = read_file(argv[2]);
        package(png, FES_CART_FORMAT_PNG, packed);
        CHECK(memcmp(raw, packed, sizeof raw) == 0);
        fes_cart_info_t a, b;
        REQUIRE(fes_cart_inspect(cart.data, cart.size, &a) == FES_OK);
        REQUIRE(fes_cart_inspect(png.data, png.size, &b) == FES_OK);
        CHECK(memcmp(a.sha256, b.sha256, sizeof a.sha256) == 0);
        bytes_free(&png);
    }
    rendering(cart);
    blocks(cart);
    stomp(cart);
    power_up(cart);
    game_over(cart);
    campaign(cart);
    bytes_free(&cart);
    return test_finish();
}
