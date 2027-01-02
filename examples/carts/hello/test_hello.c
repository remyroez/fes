/* Smoke test: loads hello.fes, plays a few seconds of input, and looks at the results. */
#include "test_util.h"

static fes_debug_video_t video(const fes_console_t* c) {
    fes_debug_video_t v;
    REQUIRE(fes_debug_get_video(c, &v));
    return v;
}

static void run(fes_console_t* c, uint8_t buttons, uint32_t frames) {
    REQUIRE(fes_set_input(c, 0, buttons) == FES_OK);
    console_step(c, frames); /* Fails on a trap. */
    CHECK_INT(fes_debug_get_log_count(c), 0);
}

static bool one_color(const fes_console_t* c) {
    const uint8_t* fb = fes_get_framebuffer_indices(c);
    for (size_t i = 1; i < (size_t)FES_SCREEN_WIDTH * FES_SCREEN_HEIGHT; ++i) {
        if (fb[i] != fb[0]) {
            return false;
        }
    }
    return true;
}

int main(int argc, char** argv) {
    REQUIRE(argc == 2);
    bytes_t cart = read_file(argv[1]);
    fes_console_t* c = console_new(false);
    REQUIRE(fes_load_cartridge(c, cart.data, cart.size) == FES_OK);
    const fes_cart_info_t* info = fes_get_cart_info(c);
    REQUIRE(info != NULL);
    CHECK(info->has_meta);
    CHECK(strcmp(info->key, "org.fes.hello") == 0);

    run(c, 0, 2);
    CHECK(!one_color(c));
    CHECK_INT(pcm_swing(c), 0);
    const int x = video(c).sprites[0].x;
    const int y = video(c).sprites[0].y;

    run(c, FES_BTN_RIGHT | FES_BTN_DOWN, 4);
    CHECK_INT(video(c).sprites[0].x, x + 8);
    CHECK_INT(video(c).sprites[0].y, y + 8);

    run(c, FES_BTN_A, 2);
    CHECK(pcm_swing(c) > 0);

    /* Running into the edges stops there. */
    run(c, FES_BTN_LEFT | FES_BTN_UP, 180);
    CHECK_INT(video(c).sprites[0].x, 0);
    CHECK_INT(video(c).sprites[0].y, 0);
    run(c, FES_BTN_RIGHT | FES_BTN_DOWN, 180);
    CHECK_INT(video(c).sprites[0].x, FES_SCREEN_WIDTH - 8);
    CHECK_INT(video(c).sprites[0].y, 200);
    CHECK(!one_color(c));

    fes_destroy(c);
    bytes_free(&cart);
    return test_finish();
}
