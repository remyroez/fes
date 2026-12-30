/* Checks the SDK's helpers from the inside. Logs every failure, then "done". */

#define FES_IMPLEMENT_MEM
#include <fes.h>

FES_CART_META("{\"schema\":1,\"id\":\"fes.test.sdk\",\"title\":\"SDK \\\"check\\\"\"}");

#define TEXT_(x) #x
#define TEXT(x) TEXT_(x)
#define EXPECT(condition)                                       \
    do {                                                        \
        if (!(condition)) {                                     \
            fes_log_str("line " TEXT(__LINE__) ": " #condition); \
        }                                                       \
    } while (0)

/* Through volatile pointers, so that the library versions are called instead of inlined code. */
static void* (*volatile call_memcpy)(void*, const void*, size_t) = memcpy;
static void* (*volatile call_memmove)(void*, const void*, size_t) = memmove;
static void* (*volatile call_memset)(void*, int, size_t) = memset;
static int (*volatile call_memcmp)(const void*, const void*, size_t) = memcmp;

static void check_memory_functions(void) {
    uint8_t a[16] = "0123456789abcde";
    uint8_t b[16];
    EXPECT(call_memcpy(b, a, sizeof(a)) == b);
    EXPECT(call_memcmp(a, b, sizeof(a)) == 0);
    call_memmove(b + 2, b, 8);
    EXPECT(call_memcmp(b, "010123456", 9) == 0);
    call_memcpy(b, a, sizeof(a));
    call_memmove(b, b + 2, 8);
    EXPECT(call_memcmp(b, "2345678989", 10) == 0);
    call_memset(b, 0xFF, sizeof(b));
    EXPECT(b[0] == 0xFF && b[15] == 0xFF);
    EXPECT(call_memcmp(a, b, 1) < 0 && call_memcmp(b, a, 1) > 0);
}

FES_EXPORT(fes_init) void fes_init(void) {
    check_memory_functions();

    /* 64-bit results and unsigned conversions survive the trip. */
    EXPECT(fes_frame_count() == 0);
    fes_rand_seed(42);
    EXPECT(fes_rand_u32() == 0xC2F57BD6U);
    for (int32_t i = 0; i < 100; ++i) {
        EXPECT(fes_rand_below(6) < 6U);
    }

    EXPECT(fes_spr_draw(0, -1, 10, 0, 0, 0) == FES_OK);
    EXPECT(fes_spr_draw(0, 10, 240, 0, 0, 0) == FES_OK);
    EXPECT(fes_spr_draw(0, 255, 239, 0, 3, FES_SPR_FLIP_H | FES_SPR_FLIP_V) == FES_OK);
    EXPECT(fes_spr_draw(64, 0, 0, 0, 0, 0) == FES_ERR_OUT_OF_RANGE);
    EXPECT(fes_spr_set(0, -1, 0, 0, 0, 0) == FES_ERR_OUT_OF_RANGE);
    EXPECT(fes_bg_clear(0, 0, 0) == FES_OK);
    EXPECT(fes_chr_set_tile(0, 0, (const void*)0xFFFFFFF8U, 16) == FES_ERR_FAULT);
    EXPECT(fes_raster_watch_scanline(10, 1) == FES_ERR_UNSUPPORTED);
    EXPECT(fes_save_get_size() == 0);
}

FES_EXPORT(fes_update) void fes_update(void) {
    EXPECT(fes_held(0, FES_BTN_A));
    EXPECT(fes_pressed(0, FES_BTN_LEFT | FES_BTN_UP));
    EXPECT(!fes_held(0, FES_BTN_B));
    EXPECT(!fes_held(1, FES_BTN_A));
    /* Error codes are not button masks. */
    EXPECT(!fes_held(2, 0xFF) && !fes_held(-1, 0xFF));
    EXPECT(!fes_pressed(2, 0xFF) && !fes_pressed(-1, 0xFF));

    EXPECT(fes_pulse_note(0, 69, FES_DUTY_50, 12) == FES_OK);
    EXPECT(fes_pulse_note(0, 128, FES_DUTY_50, 12) == FES_ERR_OUT_OF_RANGE);
    EXPECT(
        fes_apu_pulse(
            1, 300, FES_DUTY_75, FES_ENV_DECAY(3) | FES_ENV_LOOP, FES_SWEEP(2, true, 2),
            FES_LEN(0x50) | FES_LEN_RESET_PHASE
        ) == FES_OK
    );
    EXPECT(
        fes_apu_triangle(
            fes_apu_note_to_period(FES_NOTE_TRIANGLE, 57), FES_LINEAR(20), FES_LEN_HOLD
        ) == FES_OK
    );
    EXPECT(
        fes_apu_noise(fes_apu_note_to_period(FES_NOTE_NOISE, 5), 1, FES_ENV_VOLUME(8), FES_LEN_HOLD) ==
        FES_OK
    );
    EXPECT(fes_apu_dmc_active() == 0);
    fes_log_str("done");
}
