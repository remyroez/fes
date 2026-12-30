/*
 * FES NES Suite: a diagnostic cartridge for docs/spec.md section 9.1.
 *
 * Menu: Up/Down/Select choose, A/Start run. In a test, B or Start return to the menu, except in the
 * input test, where every button is monitored and Select+Start returns.
 *
 * Any API call that fails unexpectedly logs "FAIL line N"; the headless test requires none.
 */

#define FES_IMPLEMENT_MEM
#include <fes.h>

FES_CART_META(
    "{\"schema\":1,\"id\":\"org.fes.nes-suite\",\"title\":\"FES NES Suite\","
    "\"author\":\"FES Team\",\"version\":\"0.1.0\",\"save_bytes\":256}"
);

#define TEXT_(x) #x
#define TEXT(x) TEXT_(x)
#define OK(call)                                      \
    do {                                              \
        if ((call) < 0) {                             \
            fes_log_str("FAIL line " TEXT(__LINE__)); \
        }                                             \
    } while (0)

/* ---- CHR layout ---- */

/* BG table 0: banks 0..3 (set A) or 8..11 (set B). OBJ table 1: banks 4..7. */
#define BANK_FONT 0
#define BANK_PATTERN 1
#define BANK_ANIM_STILL 2
#define BANK_SPRITE 4
#define BANK_SET_B 8
#define BANK_ANIM 12 /* Four frames: 12..15. */

enum {
    T_SOLID1 = 64,
    T_SOLID2,
    T_SOLID3,
    T_STRIPES,
    T_CELL,
    T_FRAME_TL,
    T_FRAME_TR,
    T_FRAME_BL,
    T_FRAME_BR,
    T_DOT,
    T_CHECKER,
    T_BRICK,
    T_PATTERN_END,
    T_WATER = 128,
    T_COIN = 129
};

enum { S_TOP = 0, S_BOTTOM, S_HITLINE, S_STRIPES, S_COUNT };

/* 5x7 glyphs of ASCII 32..95, one byte per column, bit 0 at the top. */
static const uint8_t font[64][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x5F, 0x00, 0x00}, {0x00, 0x07, 0x00, 0x07, 0x00},
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, {0x24, 0x2A, 0x7F, 0x2A, 0x12}, {0x23, 0x13, 0x08, 0x64, 0x62},
    {0x36, 0x49, 0x55, 0x22, 0x50}, {0x00, 0x05, 0x03, 0x00, 0x00}, {0x00, 0x1C, 0x22, 0x41, 0x00},
    {0x00, 0x41, 0x22, 0x1C, 0x00}, {0x14, 0x08, 0x3E, 0x08, 0x14}, {0x08, 0x08, 0x3E, 0x08, 0x08},
    {0x00, 0x50, 0x30, 0x00, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08}, {0x00, 0x60, 0x60, 0x00, 0x00},
    {0x20, 0x10, 0x08, 0x04, 0x02}, {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00},
    {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4B, 0x31}, {0x18, 0x14, 0x12, 0x7F, 0x10},
    {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3C, 0x4A, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03},
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1E}, {0x00, 0x36, 0x36, 0x00, 0x00},
    {0x00, 0x56, 0x36, 0x00, 0x00}, {0x08, 0x14, 0x22, 0x41, 0x00}, {0x14, 0x14, 0x14, 0x14, 0x14},
    {0x00, 0x41, 0x22, 0x14, 0x08}, {0x02, 0x01, 0x51, 0x09, 0x06}, {0x32, 0x49, 0x79, 0x41, 0x3E},
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22},
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 0x09, 0x09, 0x09, 0x01},
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, {0x7F, 0x08, 0x08, 0x08, 0x7F}, {0x00, 0x41, 0x7F, 0x41, 0x00},
    {0x20, 0x40, 0x41, 0x3F, 0x01}, {0x7F, 0x08, 0x14, 0x22, 0x41}, {0x7F, 0x40, 0x40, 0x40, 0x40},
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, {0x7F, 0x04, 0x08, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E},
    {0x7F, 0x09, 0x09, 0x09, 0x06}, {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 0x09, 0x19, 0x29, 0x46},
    {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7F, 0x01, 0x01}, {0x3F, 0x40, 0x40, 0x40, 0x3F},
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F}, {0x63, 0x14, 0x08, 0x14, 0x63},
    {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43}, {0x00, 0x7F, 0x41, 0x41, 0x00},
    {0x02, 0x04, 0x08, 0x10, 0x20}, {0x00, 0x41, 0x41, 0x7F, 0x00}, {0x04, 0x02, 0x01, 0x02, 0x04},
    {0x40, 0x40, 0x40, 0x40, 0x40},
};

static void load_tile(int32_t bank, int32_t tile, const uint8_t pixels[64]) {
    OK(fes_chr_set_tile(bank, tile, pixels, 64));
}

static void load_font(int32_t bank, bool bold) {
    for (int32_t c = 0; c < 64; ++c) {
        uint8_t px[64] = {0};
        for (int32_t x = 0; x < 5; ++x) {
            for (int32_t y = 0; y < 7; ++y) {
                if ((font[c][x] >> y) & 1) {
                    px[y * 8 + x + 1] = 3;
                    if (bold) {
                        px[y * 8 + x + 2] = 3;
                    }
                }
            }
        }
        load_tile(bank, c, px);
    }
}

static int32_t pattern_pixel(int32_t tile, int32_t x, int32_t y) {
    switch (tile) {
    case T_SOLID1:
        return 1;
    case T_SOLID2:
        return 2;
    case T_SOLID3:
        return 3;
    case T_STRIPES:
        return x / 2;
    case T_CELL:
        return x == 0 || y == 0 ? 2 : 0;
    case T_FRAME_TL:
        return x == 0 || y == 0 ? 2 : 1;
    case T_FRAME_TR:
        return x == 7 || y == 0 ? 2 : 1;
    case T_FRAME_BL:
        return x == 0 || y == 7 ? 2 : 1;
    case T_FRAME_BR:
        return x == 7 || y == 7 ? 2 : 1;
    case T_DOT:
        return (x == 3 || x == 4) && (y == 3 || y == 4) ? 1 : 0;
    case T_CHECKER:
        return ((x / 4) ^ (y / 4)) != 0 ? 1 : 2;
    default: /* T_BRICK */
        return (y % 4 == 3) || ((x + (y / 4) * 4) % 8 == 7) ? 0 : 1;
    }
}

/* Set B rotates the colors, so that a 4 KiB switch is obvious. */
static void load_patterns(int32_t bank, bool rotate) {
    for (int32_t tile = T_SOLID1; tile < T_PATTERN_END; ++tile) {
        uint8_t px[64];
        for (int32_t i = 0; i < 64; ++i) {
            int32_t v = pattern_pixel(tile, i % 8, i / 8);
            if (rotate && v != 0) {
                v = v % 3 + 1;
            }
            px[i] = (uint8_t)v;
        }
        load_tile(bank, tile - T_SOLID1, px);
    }
}

static void load_animation(int32_t bank, int32_t frame) {
    static const int32_t coin_width[4] = {4, 3, 1, 3};
    uint8_t water[64];
    uint8_t coin[64] = {0};
    for (int32_t y = 0; y < 8; ++y) {
        for (int32_t x = 0; x < 8; ++x) {
            const int32_t wave = (x + frame * 2) % 8;
            const int32_t crest = wave < 4 ? wave : 7 - wave;
            water[y * 8 + x] = (uint8_t)((y + crest) % 4 == 0 ? 3 : 2);
            const int32_t half = coin_width[frame];
            if (x >= 4 - half && x < 4 + half && y > 0 && y < 7) {
                coin[y * 8 + x] = (uint8_t)(x == 4 - half ? 3 : 1);
            }
        }
    }
    load_tile(bank, T_WATER % 64, water);
    load_tile(bank, T_COIN % 64, coin);
}

static void load_sprites(void) {
    /* An asymmetric "F" over an asymmetric foot, so that flips show. */
    static const char* const shapes[S_COUNT][8] = {
        {"33333330", "31111100", "31000000", "31111000", "31000000", "31000000", "31000220",
         "31000220"},
        {"31000000", "31000000", "31002000", "31022200", "31000000", "31000000", "31111100",
         "33333333"},
        {"00000000", "00000000", "00000000", "00000000", "00000000", "00000000", "00000000",
         "33333333"},
        {"11223300", "11223300", "11223300", "11223300", "11223300", "11223300", "11223300",
         "11223300"},
    };
    for (int32_t tile = 0; tile < S_COUNT; ++tile) {
        uint8_t px[64];
        for (int32_t i = 0; i < 64; ++i) {
            px[i] = (uint8_t)(shapes[tile][i / 8][i % 8] - '0');
        }
        load_tile(BANK_SPRITE, tile, px);
    }
}

/* ---- Text ---- */

static void text(int32_t x, int32_t y, const char* s) {
    for (; *s != '\0' && x < FES_NAMETABLE_COLS; ++s, ++x) {
        OK(fes_bg_set_tile(0, x, y, *s - 32));
    }
}

static void number(int32_t x, int32_t y, uint32_t value, int32_t digits, uint32_t base) {
    for (int32_t i = digits - 1; i >= 0; --i) {
        const uint32_t d = value % base;
        value /= base;
        OK(fes_bg_set_tile(0, x + i, y, (int32_t)(d < 10 ? '0' + d : 'A' + d - 10) - 32));
    }
}

/* ---- Common state ---- */

enum {
    SCR_MENU = 0,
    SCR_PALETTE,
    SCR_GRID,
    SCR_SCROLL,
    SCR_SPRITES,
    SCR_RASTER,
    SCR_CHR,
    SCR_APU,
    SCR_INPUT,
    SCR_COUNT
};

#define ITEM_COUNT (SCR_COUNT - 1)

static const char* const titles[ITEM_COUNT] = {
    "PALETTE & BACKDROP", "TILE & ATTRIBUTE GRID", "SCROLL & MIRRORING", "SPRITES & OAM",
    "RASTER & SPRITE 0",  "CHR BANK SWITCHING",    "APU & SOUND DRIVER", "INPUT, SRAM & STATE",
};

static int32_t screen;
static int32_t cursor;
static uint32_t ticks; /* Frames spent on the current screen. */

static const uint8_t bg_colors[4][3] = {
    {0x16, 0x2A, 0x30}, {0x12, 0x22, 0x30}, {0x19, 0x29, 0x30}, {0x17, 0x27, 0x30}};
static const uint8_t obj_colors[4][3] = {
    {0x16, 0x27, 0x30}, {0x12, 0x2C, 0x30}, {0x1A, 0x2A, 0x30}, {0x14, 0x24, 0x30}};

static void default_bg_palettes(void) {
    for (int32_t p = 0; p < 4; ++p) {
        OK(fes_pal_set_bg(p, bg_colors[p][0], bg_colors[p][1], bg_colors[p][2]));
    }
}

/* ---- 1: palette ---- */

#define PAL_TOP 48
#define PAL_BOTTOM (PAL_TOP + 8 * 16)

static int32_t backdrop_index;

static void palette_enter(void) {
    backdrop_index = 0;
    for (int32_t band = 0; band < 8; ++band) {
        number(4, 6 + band * 2, (uint32_t)(band * 8), 2, 16);
        for (int32_t i = 0; i < 8; ++i) {
            const int32_t tile = i % 2 == 0 ? T_SOLID1 : T_SOLID2;
            for (int32_t k = 0; k < 4; ++k) {
                OK(fes_bg_set_tile(0, 8 + i * 2 + k % 2, 6 + band * 2 + k / 2, tile));
            }
            OK(fes_bg_set_attr(0, 4 + i, 3 + band, i / 2));
        }
        OK(fes_raster_watch_scanline(PAL_TOP + band * 16, 1));
    }
    OK(fes_raster_watch_scanline(PAL_BOTTOM, 1));

    text(2, 4, "64 MASTER COLORS (HEX)");
    text(2, 22, "BG0     BG1     BG2     BG3");
    for (int32_t p = 0; p < 4; ++p) {
        for (int32_t k = 0; k < 4; ++k) {
            OK(fes_bg_set_tile(0, 2 + p * 8 + k, 23, T_STRIPES));
        }
        OK(fes_bg_set_attr(0, 1 + p * 4, 11, p));
        OK(fes_bg_set_attr(0, 2 + p * 4, 11, p));
        for (int32_t k = 0; k < 2; ++k) {
            OK(fes_spr_set(p * 2 + k, 16 + p * 64 + k * 8, 208, S_STRIPES, p, 0));
        }
    }
    text(2, 25, "OBJ0-3 BELOW. INDEX 0 = CLEAR");
    text(2, 28, "A:BACKDROP  B:MENU");
}

static void palette_update(void) {
    static const uint8_t backdrops[5] = {0x0F, 0x01, 0x06, 0x0A, 0x00};
    if (fes_pressed(0, FES_BTN_A)) {
        backdrop_index = (backdrop_index + 1) % 5;
        OK(fes_pal_set_backdrop(backdrops[backdrop_index]));
    }
    default_bg_palettes();
}

static void palette_scanline(int32_t scanline) {
    if (scanline >= PAL_BOTTOM) {
        default_bg_palettes();
        return;
    }
    const int32_t first = (scanline - PAL_TOP) / 16 * 8;
    for (int32_t p = 0; p < 4; ++p) {
        OK(fes_pal_set_bg(p, first + p * 2, first + p * 2 + 1, 0x30));
    }
}

/* ---- 2: tiles and attributes ---- */

static int32_t grid_layout;
static int32_t grid_view;

static void grid_draw(void) {
    static const char* const layouts[3] = {"CHECKER", "COLUMNS", "ROWS   "};
    for (int32_t by = 2; by < 13; ++by) {
        for (int32_t bx = 0; bx < 16; ++bx) {
            for (int32_t k = 0; k < 4; ++k) {
                const int32_t tile = grid_view == 0 ? T_FRAME_TL + k : T_CELL;
                OK(fes_bg_set_tile(0, bx * 2 + k % 2, by * 2 + k / 2, tile));
            }
            const int32_t pal = grid_layout == 0 ? bx + by : grid_layout == 1 ? bx : by;
            OK(fes_bg_set_attr(0, bx, by, pal % 4));
        }
    }
    text(9, 2, layouts[grid_layout]);
    text(17, 2, grid_view == 0 ? "16X16 CELLS" : "8X8 TILES  ");
}

static void grid_enter(void) {
    grid_layout = 0;
    grid_view = 0;
    text(2, 2, "ATTR:");
    text(2, 27, "A:PALETTES  LEFT/RIGHT:VIEW");
    text(2, 28, "B:MENU");
    grid_draw();
}

static void grid_update(void) {
    bool redraw = false;
    if (fes_pressed(0, FES_BTN_A)) {
        grid_layout = (grid_layout + 1) % 3;
        redraw = true;
    }
    if (fes_pressed(0, FES_BTN_LEFT | FES_BTN_RIGHT)) {
        grid_view ^= 1;
        redraw = true;
    }
    if (redraw) {
        grid_draw();
    }
}

/* ---- 3: scroll and mirroring ---- */

#define HUD_HEIGHT 32

static int32_t scroll_x, scroll_y, mirroring;
static bool auto_scroll;

static void scroll_show(void) {
    static const char* const names[3] = {"HORIZONTAL", "VERTICAL  ", "SINGLE    "};
    text(10, 1, names[mirroring]);
    number(4, 2, (uint32_t)scroll_x, 3, 10);
    number(10, 2, (uint32_t)scroll_y, 3, 10);
    text(19, 2, auto_scroll ? "ON " : "OFF");
    OK(fes_raster_set_split(0, HUD_HEIGHT, scroll_x, scroll_y));
}

static void scroll_enter(void) {
    scroll_x = 0;
    scroll_y = 0;
    mirroring = FES_MIRROR_VERTICAL;
    auto_scroll = false;
    for (int32_t nt = 0; nt < 2; ++nt) {
        OK(fes_bg_clear(nt, nt == 0 ? T_DOT : T_CELL, nt == 0 ? 0 : 2));
        for (int32_t y = 6; y < 30; y += 8) {
            for (int32_t x = 2; x < 32; x += 10) {
                OK(fes_bg_set_tile(nt, x, y, 'N' - 32));
                OK(fes_bg_set_tile(nt, x + 1, y, 'T' - 32));
                OK(fes_bg_set_tile(nt, x + 2, y, '0' + nt - 32));
                OK(fes_bg_set_tile(nt, x + 3, y, y / 8 + '@' + 1 - 32));
            }
        }
    }
    for (int32_t x = 0; x < 32; ++x) {
        for (int32_t y = 0; y < 4; ++y) {
            OK(fes_bg_set_tile(0, x, y, 0));
        }
    }
    text(2, 0, "DPAD:MOVE A:MIRROR SEL:AUTO");
    text(2, 1, "MIRROR:");
    text(2, 2, "X:    Y:    AUTO:");
    scroll_show();
}

static void scroll_update(void) {
    const int32_t held = fes_btn_held(0);
    if (fes_pressed(0, FES_BTN_A)) {
        mirroring = (mirroring + 1) % 3;
        OK(fes_bg_set_mirroring(mirroring));
    }
    if (fes_pressed(0, FES_BTN_SELECT)) {
        auto_scroll = !auto_scroll;
    }
    scroll_x += ((held & FES_BTN_RIGHT) ? 2 : 0) - ((held & FES_BTN_LEFT) ? 2 : 0) + auto_scroll;
    scroll_y += ((held & FES_BTN_DOWN) ? 2 : 0) - ((held & FES_BTN_UP) ? 2 : 0) + auto_scroll;
    scroll_x = (scroll_x + 512) % 512;
    scroll_y = (scroll_y + 480) % 480;
    scroll_show();
}

/* ---- 4: sprites ---- */

#define ROW_SPRITES 9
#define ROW_Y 208

static bool tall;
static int32_t row_count;

static void sprites_draw(void) {
    OK(fes_spr_set_mode(tall ? FES_SPR_MODE_8X16 : FES_SPR_MODE_8X8));
    /* 8x16 sprites take table 1 from bit 0 of the tile number: tiles S_TOP and S_BOTTOM. */
    const int32_t tile = tall ? S_TOP + 1 : S_TOP;
    int32_t index = 0;
    for (int32_t i = 0; i < ROW_SPRITES; ++i, ++index) {
        if (i < row_count) {
            OK(fes_spr_set(index, 32 + i * 20, ROW_Y, tile, i % 4, 0));
        } else {
            OK(fes_spr_hide(index));
        }
    }
    for (int32_t i = 0; i < 4; ++i, ++index) {
        OK(fes_spr_set(index, 40 + i * 24, 48, tile, 0, i * FES_SPR_FLIP_H));
    }
    /* Both over the BG block: the first one behind it, the second in front. */
    OK(fes_spr_set(index++, 164, 64, tile, 1, FES_SPR_BEHIND_BG));
    OK(fes_spr_set(index++, 204, 64, tile, 1, 0));
    for (int32_t i = 0; index < FES_SPRITE_COUNT; ++i, ++index) {
        const int32_t sway = (int32_t)((ticks / 4 + (uint32_t)(i / 7)) % 16);
        OK(fes_spr_set(index, 48 + (i % 7) * 24 + sway, 88 + (i / 7) * 16, tile, i % 4, 0));
    }
    text(7, 2, tall ? "8X16" : "8X8 ");
}

static void sprites_enter(void) {
    tall = false;
    row_count = ROW_SPRITES;
    text(2, 2, "SIZE:");
    text(2, 3, "OVERFLOW:");
    text(4, 5, "NONE H  V  HV");
    text(20, 6, "BEHIND FRONT");
    for (int32_t x = 20; x < 28; ++x) {
        for (int32_t y = 8; y < 10; ++y) {
            OK(fes_bg_set_tile(0, x, y, T_STRIPES));
        }
    }
    text(1, 29, "A:SIZE LEFT/RIGHT:8/9 B:MENU");
    sprites_draw();
}

static void sprites_update(void) {
    if (fes_pressed(0, FES_BTN_A)) {
        tall = !tall;
    }
    if (fes_pressed(0, FES_BTN_LEFT | FES_BTN_RIGHT)) {
        row_count = row_count == ROW_SPRITES ? ROW_SPRITES - 1 : ROW_SPRITES;
    }
    sprites_draw();
    text(12, 3, (fes_video_get_status() & FES_STATUS_SPRITE_OVERFLOW) ? "YES" : "NO ");
    number(16, 3, (uint32_t)row_count, 1, 10);
    text(18, 3, "IN LOWEST ROW");
}

/* ---- 5: raster effects ---- */

enum { RASTER_HIT = 0, RASTER_PARALLAX, RASTER_WAVE, RASTER_MODES };

static int32_t raster_mode;
static bool use_split;
static int32_t camera;
static int32_t hit_x, hit_y;

static void raster_setup(void) {
    static const char* const names[RASTER_MODES] = {"SPRITE 0 HUD", "PARALLAX    ", "WAVE        "};
    fes_raster_clear();
    OK(fes_spr_hide(0));
    text(8, 0, names[raster_mode]);
    text(2, 1, "                    ");
    text(2, 2, "                    ");
    if (raster_mode == RASTER_HIT) {
        hit_x = 0;
        hit_y = 0;
        text(2, 1, "HIT:     X:    Y:");
        text(2, 2, use_split ? "METHOD: SPLIT   " : "METHOD: CALLBACK");
        /* Only the bottom line of sprite 0 is opaque: it hits on line 31. */
        OK(fes_spr_set(0, 8, HUD_HEIGHT - 8, S_HITLINE, 0, 0));
        if (!use_split) {
            OK(fes_raster_watch_sprite0(1));
        }
    } else if (raster_mode == RASTER_WAVE) {
        OK(fes_raster_watch_scanline(-1, 1));
    }
}

static void raster_enter(void) {
    raster_mode = RASTER_HIT;
    use_split = false;
    camera = 0;
    for (int32_t nt = 0; nt < 2; ++nt) {
        for (int32_t y = 4; y < 30; ++y) {
            for (int32_t x = 0; x < 32; ++x) {
                int32_t tile = 0;
                if (x % (nt == 0 ? 8 : 4) == 0) {
                    tile = nt == 0 ? T_SOLID1 : T_SOLID2;
                } else if (y % 4 == 0) {
                    tile = T_BRICK;
                }
                OK(fes_bg_set_tile(nt, x, y, tile));
            }
        }
        for (int32_t by = 2; by < 15; ++by) {
            for (int32_t bx = 0; bx < 16; ++bx) {
                OK(fes_bg_set_attr(nt, bx, by, by % 4));
            }
        }
    }
    for (int32_t x = 0; x < 32; ++x) {
        OK(fes_bg_set_tile(0, x, 3, T_SOLID3));
    }
    text(2, 0, "MODE:");
    text(22, 0, "A:MODE");
    text(22, 1, "L/R:HOW");
    text(22, 2, "B:MENU");
    raster_setup();
}

static void raster_update(void) {
    if (fes_pressed(0, FES_BTN_A)) {
        raster_mode = (raster_mode + 1) % RASTER_MODES;
        raster_setup();
    }
    if (raster_mode == RASTER_HIT && fes_pressed(0, FES_BTN_LEFT | FES_BTN_RIGHT)) {
        use_split = !use_split;
        raster_setup();
    }
    camera = (camera + 1) % 512;
    OK(fes_bg_set_scroll(0, 0));
    if (raster_mode == RASTER_HIT) {
        text(7, 1, (fes_video_get_status() & FES_STATUS_SPRITE0_HIT) ? "YES" : "NO ");
        number(13, 1, (uint32_t)hit_x, 3, 10);
        number(19, 1, (uint32_t)hit_y, 3, 10);
        if (use_split) {
            OK(fes_raster_set_split(0, HUD_HEIGHT, camera, 0));
        }
    } else if (raster_mode == RASTER_PARALLAX) {
        for (int32_t i = 0; i < FES_RASTER_SPLIT_COUNT; ++i) {
            OK(fes_raster_set_split(i, HUD_HEIGHT + i * 26, camera * (i + 1) / 2, 0));
        }
    }
}

static void raster_scanline(int32_t scanline) {
    static const uint8_t wave[16] = {0, 3, 6, 7, 8, 7, 6, 3, 0, 1, 2, 3, 4, 3, 2, 1};
    if (scanline < HUD_HEIGHT) {
        OK(fes_bg_set_scroll(0, 0));
    } else {
        OK(fes_bg_set_scroll(wave[((uint32_t)scanline / 2 + ticks / 2) % 16], 0));
    }
}

/* ---- 6: CHR banks ---- */

static bool set_b, anim_paused;
static int32_t anim_period;
static uint32_t anim_ticks;

static void chr_map(void) {
    OK(fes_chr_map_4k(0, set_b ? BANK_SET_B : BANK_FONT));
    const int32_t frame = (int32_t)(anim_ticks / (uint32_t)anim_period % 4);
    OK(fes_chr_map_1k(2, BANK_ANIM + frame));
    number(17, 3, (uint32_t)(BANK_ANIM + frame), 2, 10);
    text(17, 4, set_b ? "B" : "A");
    number(17, 5, (uint32_t)anim_period, 1, 10);
}

static void chr_enter(void) {
    set_b = false;
    anim_paused = false;
    anim_period = 8;
    anim_ticks = 0;
    text(2, 3, "1K SLOT 2 BANK:");
    text(2, 4, "4K TABLE 0 SET:");
    text(2, 5, "FRAMES/STEP:");
    text(2, 7, "WATER");
    for (int32_t x = 2; x < 30; ++x) {
        for (int32_t y = 8; y < 14; ++y) {
            OK(fes_bg_set_tile(0, x, y, T_WATER));
        }
    }
    text(2, 15, "COINS");
    for (int32_t x = 2; x < 30; x += 2) {
        for (int32_t y = 16; y < 20; y += 2) {
            OK(fes_bg_set_tile(0, x, y, T_COIN));
        }
    }
    text(2, 21, "STATIC TILES");
    for (int32_t tile = T_SOLID1; tile < T_PATTERN_END; ++tile) {
        const int32_t x = 2 + (tile - T_SOLID1) * 2;
        OK(fes_bg_set_tile(0, x, 23, tile));
    }
    for (int32_t bx = 0; bx < 16; ++bx) {
        OK(fes_bg_set_attr(0, bx, 4, 1));
        OK(fes_bg_set_attr(0, bx, 5, 1));
        OK(fes_bg_set_attr(0, bx, 6, 1));
        OK(fes_bg_set_attr(0, bx, 8, 3));
        OK(fes_bg_set_attr(0, bx, 9, 3));
    }
    text(2, 27, "A:4K SET  LEFT/RIGHT:SPEED");
    text(2, 28, "SELECT:PAUSE  B:MENU");
    chr_map();
}

static void chr_update(void) {
    if (fes_pressed(0, FES_BTN_A)) {
        set_b = !set_b;
    }
    if (fes_pressed(0, FES_BTN_LEFT | FES_BTN_RIGHT)) {
        anim_period = anim_period == 8 ? 1 : 8;
    }
    if (fes_pressed(0, FES_BTN_SELECT)) {
        anim_paused = !anim_paused;
    }
    if (!anim_paused) {
        ++anim_ticks;
    }
    chr_map();
}

/* ---- 7: APU and sound driver ---- */

enum {
    APU_DUTY = 0,
    APU_SWEEP,
    APU_ENVELOPE,
    APU_TRIANGLE,
    APU_NOISE,
    APU_DMC,
    APU_SFX,
    APU_BGM,
    APU_ROWS
};

/* Song 0: pulse 1, pulse 2, triangle. */
static const uint8_t bgm_bank[] = {
    'F', 'B', 'G', 'M', 1, 0, 1, 0, 12, 0, 0, 0,
    0x07, 0, 0, 0, 28, 0, 0, 0, 39, 0, 0, 0, 48, 0, 0, 0,
    0x82, 8, 0x84, 2, 0x83, 0x18, 72, 76, 79, 76, 0x80,
    0x82, 16, 0x84, 1, 0x83, 0x14, 60, 67, 0x80,
    0x82, 32, 48, 43, 0x80,
};
/* Effect 0: a blip on pulse 1. Effect 1: a crash on noise. */
static const uint8_t sfx_bank[] = {
    'F', 'S', 'F', 'X', 1, 0, 2, 0, 16, 0, 0, 0, 24, 0, 0, 0,
    0x01, 0, 0, 0, 32, 0, 0, 0,
    0x08, 0, 0, 0, 43, 0, 0, 0,
    0x82, 4, 0x84, 0, 0x83, 0x1F, 84, 88, 91, 96, 0x80,
    0x83, 0x03, 0x82, 20, 0x08, 0x80,
};

#define DMC_BYTES 513

static const uint8_t apu_options[APU_ROWS] = {4, 3, 3, 3, 2, 2, 2, 3};
static int32_t apu_row;
static int32_t apu_param[APU_ROWS];
static uint32_t dmc_finished;

static void apu_show(void) {
    static const char* const names[APU_ROWS] = {
        "PULSE1 DUTY", "PULSE2 SWEEP", "PULSE1 ENVELOPE", "TRIANGLE LINEAR",
        "NOISE MODE",  "DMC SAMPLE",   "SFX (BORROWS)",   "BGM DRIVER",
    };
    static const char* const values[APU_ROWS][4] = {
        {"12.5%", "25%  ", "50%  ", "75%  "}, {"NONE ", "UP   ", "DOWN ", ""},
        {"CONST", "DECAY", "LOOP ", ""},      {"HOLD ", "SHORT", "LONG ", ""},
        {"LONG ", "SHORT", "", ""},           {"ONCE ", "LOOP ", "", ""},
        {"BLIP ", "CRASH", "", ""},           {"PLAY ", "PAUSE", "STOP ", ""},
    };
    for (int32_t i = 0; i < APU_ROWS; ++i) {
        text(2, 5 + i * 2, i == apu_row ? ">" : " ");
        text(4, 5 + i * 2, names[i]);
        text(22, 5 + i * 2, values[i][apu_param[i]]);
    }
}

static void apu_status(void) {
    number(13, 22, (uint32_t)fes_apu_dmc_active(), 1, 10);
    number(23, 22, dmc_finished, 2, 10);
}

static void apu_enter(void) {
    uint8_t sample[DMC_BYTES];
    for (int32_t i = 0; i < DMC_BYTES; ++i) {
        sample[i] = (i / 4) % 2 == 0 ? 0xFF : 0x00;
    }
    OK(fes_apu_dmc_write(0, sample, DMC_BYTES));
    OK(fes_sfx_load_bank(sfx_bank, sizeof(sfx_bank)));
    OK(fes_bgm_load(bgm_bank, sizeof(bgm_bank)));
    apu_row = 0;
    dmc_finished = 0;
    for (int32_t i = 0; i < APU_ROWS; ++i) {
        apu_param[i] = 0;
    }
    text(2, 22, "DMC ACTIVE:   FINISH:");
    text(2, 26, "UP/DOWN:ROW  LEFT/RIGHT:OPT");
    text(2, 27, "A:PLAY  SELECT:SILENCE");
    text(2, 28, "B:MENU");
    apu_show();
    apu_status();
}

static void silence(void) {
    OK(fes_bgm_stop());
    OK(fes_sfx_stop(-1));
    OK(fes_apu_dmc_stop()); /* Claims the DMC channel, so release afterwards. */
    OK(fes_apu_release(-1));
}

static void apu_play(void) {
    const int32_t option = apu_param[apu_row];
    const int32_t period = fes_apu_note_to_period(FES_NOTE_PULSE, 69);
    switch (apu_row) {
    case APU_DUTY:
        OK(fes_apu_pulse(
            FES_APU_PULSE1, period, option, FES_ENV_VOLUME(12), FES_SWEEP_NONE,
            FES_LEN(60) | FES_LEN_RESET_PHASE
        ));
        break;
    case APU_SWEEP: {
        const int32_t sweep = option == 0   ? FES_SWEEP_NONE
                              : option == 1 ? FES_SWEEP(2, true, 3)
                                            : FES_SWEEP(2, false, 3);
        OK(fes_apu_pulse(
            FES_APU_PULSE2, period, FES_DUTY_50, FES_ENV_VOLUME(12), sweep, FES_LEN(90)
        ));
        break;
    }
    case APU_ENVELOPE: {
        const int32_t env = option == 0   ? FES_ENV_VOLUME(10)
                            : option == 1 ? FES_ENV_DECAY(3)
                                          : FES_ENV_DECAY(3) | FES_ENV_LOOP;
        OK(fes_apu_pulse(FES_APU_PULSE1, period, FES_DUTY_25, env, FES_SWEEP_NONE, FES_LEN(90)));
        break;
    }
    case APU_TRIANGLE: {
        const int32_t linear = option == 0   ? FES_LINEAR_HOLD
                               : option == 1 ? FES_LINEAR(30)
                                             : FES_LINEAR(120);
        OK(fes_apu_triangle(
            fes_apu_note_to_period(FES_NOTE_TRIANGLE, 57), linear, FES_LEN(120)
        ));
        break;
    }
    case APU_NOISE:
        OK(fes_apu_noise(
            fes_apu_note_to_period(FES_NOTE_NOISE, 8), option, FES_ENV_VOLUME(10), FES_LEN(60)
        ));
        break;
    case APU_DMC:
        OK(fes_apu_dmc_play(
            fes_apu_note_to_period(FES_NOTE_DMC, 15), 0, DMC_BYTES,
            option == 0 ? FES_DMC_IRQ : FES_DMC_LOOP
        ));
        break;
    case APU_SFX:
        OK(fes_sfx_play(option, 128));
        break;
    default:
        if (option == 0) {
            OK(fes_bgm_play(0, 1));
        } else if (option == 1) {
            OK(fes_bgm_pause(1));
        } else {
            OK(fes_bgm_stop());
        }
        break;
    }
}

static void apu_update(void) {
    bool redraw = false;
    if (fes_pressed(0, FES_BTN_UP)) {
        apu_row = (apu_row + APU_ROWS - 1) % APU_ROWS;
        redraw = true;
    }
    if (fes_pressed(0, FES_BTN_DOWN)) {
        apu_row = (apu_row + 1) % APU_ROWS;
        redraw = true;
    }
    if (fes_pressed(0, FES_BTN_LEFT | FES_BTN_RIGHT)) {
        const int32_t count = apu_options[apu_row];
        const int32_t step = fes_pressed(0, FES_BTN_RIGHT) ? 1 : count - 1;
        apu_param[apu_row] = (apu_param[apu_row] + step) % count;
        redraw = true;
    }
    if (fes_pressed(0, FES_BTN_SELECT)) {
        silence();
    }
    if (fes_pressed(0, FES_BTN_A)) {
        apu_play();
    }
    if (redraw) {
        apu_show();
    }
    apu_status();
}

/* ---- 8: input, save data, save states ---- */

typedef struct record {
    uint8_t magic[2];
    uint8_t version;
    uint8_t check;
    uint32_t value;
} record_t;

static uint32_t sram_value;

static uint8_t record_check(uint32_t value) {
    return (uint8_t)(0x5A ^ value ^ (value >> 8) ^ (value >> 16) ^ (value >> 24));
}

static void sram_load(void) {
    record_t r = {{0, 0}, 0, 0, 0};
    const char* status = "BAD  ";
    sram_value = 0;
    if (fes_save_read(0, &r, sizeof(r)) == (int32_t)sizeof(r)) {
        if (r.magic[0] == 'N' && r.magic[1] == 'S' && r.version == 1 &&
            r.check == record_check(r.value)) {
            sram_value = r.value;
            status = "OK   ";
        } else if (r.magic[0] == 0 && r.magic[1] == 0) {
            status = "EMPTY";
        }
    }
    text(8, 12, status);
    number(14, 11, sram_value, 5, 10);
}

static void sram_store(const record_t* r) {
    OK(fes_save_write(0, r, sizeof(*r)));
    OK(fes_save_commit());
    sram_load();
}

static void input_enter(void) {
    text(6, 4, "A  B  SL ST U  D  L  R");
    text(2, 6, "1P");
    text(2, 8, "2P");
    text(2, 11, "SRAM VALUE:");
    text(2, 12, "SRAM:");
    text(2, 14, "A:SAVE+1  B:LOAD  LEFT:ERASE");
    text(2, 17, "FRAME:");
    text(2, 18, "PRNG:");
    text(2, 20, "SAVE A STATE, WAIT, LOAD IT:");
    text(2, 21, "BOTH VALUES MUST REPEAT.");
    text(2, 28, "SELECT+START:MENU");
    sram_load();
}

static void input_update(void) {
    for (int32_t player = 0; player < 2; ++player) {
        const int32_t held = fes_btn_held(player);
        for (int32_t bit = 0; bit < 8; ++bit) {
            text(6 + bit * 3, 6 + player * 2, (held >> bit) & 1 ? "*" : ".");
        }
    }
    if (fes_pressed(0, FES_BTN_A)) {
        const uint32_t next = (sram_value + 1) % 100000;
        const record_t r = {{'N', 'S'}, 1, record_check(next), next};
        sram_store(&r);
    }
    if (fes_pressed(0, FES_BTN_B)) {
        sram_load();
    }
    if (fes_pressed(0, FES_BTN_LEFT)) {
        const record_t r = {{0, 0}, 0, 0, 0};
        sram_store(&r);
    }
    const uint32_t random = fes_rand_u32();
    number(9, 17, (uint32_t)fes_frame_count(), 8, 10);
    number(9, 18, random, 8, 16);
    OK(fes_spr_set(0, (int32_t)(random % 240), 184 + (int32_t)((random >> 8) % 24), S_TOP, 1, 0));
}

/* ---- Menu and dispatch ---- */

static void menu_draw(void) {
    for (int32_t i = 0; i < ITEM_COUNT; ++i) {
        text(3, 7 + i * 2, i == cursor ? ">" : " ");
    }
}

static void menu_enter(void) {
    text(9, 3, "FES NES SUITE");
    for (int32_t i = 0; i < ITEM_COUNT; ++i) {
        number(5, 7 + i * 2, (uint32_t)(i + 1), 1, 10);
        text(7, 7 + i * 2, titles[i]);
    }
    text(3, 25, "UP/DOWN/SELECT:CHOOSE");
    text(3, 26, "A/START:RUN");
    menu_draw();
}

/* Back to a known state, then draw the new screen. */
static void enter(int32_t next) {
    screen = next;
    ticks = 0;
    silence();
    fes_raster_clear();
    OK(fes_spr_clear_all());
    OK(fes_spr_set_mode(FES_SPR_MODE_8X8));
    OK(fes_chr_map_4k(0, BANK_FONT));
    OK(fes_bg_set_mirroring(FES_MIRROR_VERTICAL));
    OK(fes_bg_set_scroll(0, 0));
    OK(fes_bg_clear(0, 0, 0));
    OK(fes_bg_clear(1, 0, 0));
    OK(fes_pal_set_backdrop(0x0F));
    default_bg_palettes();

    if (screen != SCR_MENU && screen != SCR_SCROLL && screen != SCR_RASTER) {
        text(2, 1, titles[screen - 1]);
    }
    switch (screen) {
    case SCR_PALETTE:
        palette_enter();
        break;
    case SCR_GRID:
        grid_enter();
        break;
    case SCR_SCROLL:
        scroll_enter();
        break;
    case SCR_SPRITES:
        sprites_enter();
        break;
    case SCR_RASTER:
        raster_enter();
        break;
    case SCR_CHR:
        chr_enter();
        break;
    case SCR_APU:
        apu_enter();
        break;
    case SCR_INPUT:
        input_enter();
        break;
    default:
        menu_enter();
        break;
    }
}

FES_EXPORT(fes_init) void fes_init(void) {
    load_font(BANK_FONT, false);
    load_patterns(BANK_PATTERN, false);
    load_animation(BANK_ANIM_STILL, 0);
    load_font(BANK_SET_B, true);
    load_patterns(BANK_SET_B + 1, true);
    load_animation(BANK_SET_B + 2, 2);
    for (int32_t frame = 0; frame < 4; ++frame) {
        load_animation(BANK_ANIM + frame, frame);
    }
    load_sprites();
    OK(fes_chr_set_obj_table(1));
    for (int32_t p = 0; p < 4; ++p) {
        OK(fes_pal_set_obj(p, obj_colors[p][0], obj_colors[p][1], obj_colors[p][2]));
    }
    cursor = 0;
    enter(SCR_MENU);
}

static void menu_update(void) {
    if (fes_pressed(0, FES_BTN_UP)) {
        cursor = (cursor + ITEM_COUNT - 1) % ITEM_COUNT;
    }
    if (fes_pressed(0, FES_BTN_DOWN | FES_BTN_SELECT)) {
        cursor = (cursor + 1) % ITEM_COUNT;
    }
    if (fes_pressed(0, FES_BTN_A | FES_BTN_START)) {
        enter(cursor + 1);
    } else {
        menu_draw();
    }
}

FES_EXPORT(fes_update) void fes_update(void) {
    if (screen == SCR_MENU) {
        menu_update();
        return;
    }
    const bool leave = screen == SCR_INPUT
                           ? fes_held(0, FES_BTN_SELECT) && fes_held(0, FES_BTN_START) &&
                                 fes_pressed(0, FES_BTN_SELECT | FES_BTN_START)
                           : fes_pressed(0, FES_BTN_B | FES_BTN_START);
    if (leave) {
        enter(SCR_MENU);
        return;
    }
    ++ticks;
    switch (screen) {
    case SCR_PALETTE:
        palette_update();
        break;
    case SCR_GRID:
        grid_update();
        break;
    case SCR_SCROLL:
        scroll_update();
        break;
    case SCR_SPRITES:
        sprites_update();
        break;
    case SCR_RASTER:
        raster_update();
        break;
    case SCR_CHR:
        chr_update();
        break;
    case SCR_APU:
        apu_update();
        break;
    default:
        input_update();
        break;
    }
}

FES_EXPORT(fes_on_scanline) void fes_on_scanline(int32_t scanline) {
    if (screen == SCR_PALETTE) {
        palette_scanline(scanline);
    } else if (screen == SCR_RASTER) {
        raster_scanline(scanline);
    }
}

FES_EXPORT(fes_on_sprite0_hit) void fes_on_sprite0_hit(int32_t x, int32_t y) {
    hit_x = x;
    hit_y = y;
    OK(fes_bg_set_scroll(camera, 0));
}

FES_EXPORT(fes_on_dmc_finish) void fes_on_dmc_finish(void) {
    dmc_finished = (dmc_finished + 1) % 100;
}
