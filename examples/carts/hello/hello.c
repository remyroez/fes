/*
 * hello: the smallest useful FES cartridge. The D-pad moves a sprite, A or B beeps.
 * How to build and run it: docs/cart-quickstart.md
 */

/* The compiler may call memcpy() or memset() by itself. Define this in exactly one source file. */
#define FES_IMPLEMENT_MEM
#include <fes.h>

/*
 * Always set "id". The console files save data and save states under it. Without one, a hash of the
 * cartridge is used instead, so every rebuild would start with empty save data.
 */
FES_CART_META("{\"schema\":1,\"id\":\"org.fes.hello\",\"title\":\"Hello FES\",\"version\":\"0.1.0\"}");

#define TILE_BRICK 1
#define TILE_FACE 2

#define GROUND_ROW 26 /* In 8x8 tiles, from the top. */
#define MAX_X (FES_SCREEN_WIDTH - 8)
#define MAX_Y (GROUND_ROW * 8 - 8)
#define SPEED 2

/* NES 2bpp tiles: 8 bytes with bit 0 of each pixel, then 8 bytes with bit 1. Tile 0 stays blank. */
static const uint8_t tiles[] = {
    /* TILE_BRICK */
    0xFF, 0x80, 0x80, 0x80, 0xFF, 0x08, 0x08, 0x08,
    0x00, 0x7F, 0x7F, 0x7F, 0x00, 0xF7, 0xF7, 0xF7,
    /* TILE_FACE */
    0x3C, 0x7E, 0xDB, 0xFF, 0xBD, 0xC3, 0x7E, 0x3C,
    0x00, 0x00, 0x24, 0x00, 0x42, 0x3C, 0x00, 0x00,
};

/* Global variables live as long as the console is on, and are part of save states. */
static int32_t x = 120;
static int32_t y = 112;

static void draw_player(void) {
    /* OAM entry 0, sprite palette 0. */
    fes_spr_draw(0, x, y, TILE_FACE, 0, 0);
}

static void beep(int32_t note) {
    /* Pulse channel 0 with a fading volume, for 24 / 120 seconds. */
    fes_apu_pulse(
        0, fes_apu_note_to_period(FES_NOTE_PULSE, note), FES_DUTY_50, FES_ENV_DECAY(1),
        FES_SWEEP_NONE, FES_LEN(24)
    );
}

/* Called once at power-on and after a reset. */
FES_EXPORT(fes_init) void fes_init(void) {
    /* Colors are indices 0..63 of the NES master palette. */
    fes_pal_set_backdrop(0x01);          /* Dark blue sky. */
    fes_pal_set_bg(0, 0x07, 0x17, 0x27); /* Browns. */
    fes_pal_set_obj(0, 0x16, 0x27, 0x30);

    /* Tiles 1 and up of bank 0. Backgrounds and sprites both see this bank at power-on. */
    fes_chr_set_tile(0, TILE_BRICK, tiles, 16);
    fes_chr_set_tile(0, TILE_FACE, tiles + 16, 16);

    /* The background is a 32x30 grid of tiles. Lay a floor in the bottom rows. */
    for (int32_t ty = GROUND_ROW; ty < FES_NAMETABLE_ROWS; ++ty) {
        for (int32_t tx = 0; tx < FES_NAMETABLE_COLS; ++tx) {
            fes_bg_set_tile(0, tx, ty, TILE_BRICK);
        }
    }
    draw_player();
}

/* Called 60 times per second. */
FES_EXPORT(fes_update) void fes_update(void) {
    /* "held" is true as long as the button is down. */
    if (fes_held(0, FES_BTN_LEFT)) {
        x -= SPEED;
    }
    if (fes_held(0, FES_BTN_RIGHT)) {
        x += SPEED;
    }
    if (fes_held(0, FES_BTN_UP)) {
        y -= SPEED;
    }
    if (fes_held(0, FES_BTN_DOWN)) {
        y += SPEED;
    }
    /* Keep the sprite on the screen and above the floor. */
    x = x < 0 ? 0 : x > MAX_X ? MAX_X : x;
    y = y < 0 ? 0 : y > MAX_Y ? MAX_Y : y;

    /* "pressed" is true only in the frame the button goes down. */
    if (fes_pressed(0, FES_BTN_A)) {
        beep(72); /* MIDI note C5. */
    }
    if (fes_pressed(0, FES_BTN_B)) {
        beep(60); /* C4. */
    }
    draw_player();
}
