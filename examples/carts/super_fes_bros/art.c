#include "game.h"

/* Shared glyph design from tests/carts/nes_suite/nes_suite.c. */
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

/* A little courier with a long scarf and a wing pack. */
static const char runner[][17] = {
    "......111111....", "....112222221...", "...12223332221..", "...12222222221..",
    "..1222111111111.", "..1221333333331.", "...121331333131.", "111.11331333131.",
    "122111333333311.", ".112221111111...", "...1122222311...", "..133122233131..",
    "...1112222111...", "....11111111....", "...12221.12221..", "...11111.11111.."};
static const char wings[][17] = {"11............11", "131..........131", "133111....111331",
                                 ".133331..133331.", "..133331133331..", "...1122332211...",
                                 ".....122221.....", ".....111111....."};
static const char crab[][17] = {
    "................", "................", ".1.1........1.1.", "12121......12121",
    "12221.1111.12221", ".12111222211121.", "..112222222211..", "..122333333221..",
    "..123311113321..", "..123113311321..", ".11222222222211.", "1211112222111121",
    "11.1211111121.11", "..1221....1221..", "..111......111..", "................"};
static const char mushroom[][17] = {
    "......1111......", "....11233211....", "...1222332221...", "..122222222221..",
    ".12332222233221.", ".12333222333321.", "1223322222332211", "1222222222222221",
    "1111111111111111", "....13333331....", "....13322331....", "...1333223331...",
    "...1333333331...", "....13333331....", ".....111111.....", "................"};
static const char flame[][17] = {
    "...........1....", ".......1..12....", "......12.1221...", ".....12212221...",
    "...1.12222221...", "...21122322211..", "..122223322221..", "..122233322221..",
    ".12223333332221.", ".12233333333221.", ".12233133133221.", "..123313313321..",
    "..122333333221..", "...1222222221...", "....11222211....", "......1111......"};

static int sprite_pixel(int id, int x, int y) {
    static const char feet[][17] = {"..111111111111..", ".12221.....1221.", ".1111......1111.",
                                    "....12211112221.", "....111...11111.", "................"};
    switch (id) {
    case STRIDE:
    case LEAP:
        if (y >= 13) return feet[y - 13 + (id == LEAP ? 3 : 0)][x];
        return runner[y][x];
    case RUN:
        return runner[y][x];
    case WINGS:
        return wings[y][x];
    case CLAW:
        return crab[(y + 1) % 16][x];
    case CRAB:
        return crab[y][x];
    case CAP:
        return mushroom[y][x];
    case FIRE:
        return flame[y][x];
    case LIFT:
        if (!y || y == 7) return '1';
        if (y == 1) return '3';
        return ((x + y) % 8 < 4) ? '2' : '1';
    default:
        return x == 3 || y == 3 ? '3' : '.';
    }
}

static int glyph(int ch, int x, int y) {
    return x >= 0 && x < 5 && y >= 0 && y < 7 && (font[ch - 32][x] & (1 << y));
}

static int square(int n) { return n * n; }
static int cell_pixel(int id, int x, int y, int phase) {
    int dx = x < 8 ? 7 - x : x - 8;
    int dy = y < 8 ? 7 - y : y - 8;
    int seam = (x + (y / 8) * 8) % 16;

    switch (id) {
    case TURF:
        if (y < 2) return 3;
        if (y < 4 + (x / 2) % 3) return 2;
        if (y < 7 || phase == MEADOW) return (x * 7 + y * 3) % 19 == 0 ? 2 : 1;
        return seam && y != 8 ? 2 : 1;
    case ROCK:
        if (phase == MEADOW) return ((x + y * 3) & 7) < 2 && (y & 4) ? 2 : 1;
        if (phase == CAVERN) return (x + 2 * y) % 16 < 3 ? 2 : 1;
        return seam && y % 8 ? 2 : 1;
    case BRICK:
        if (!seam || !(y % 8)) return 1;
        return y % 8 == 1 || seam == 1 ? 3 : 2;
    case WALL:
    case SPENT:
        if (dx == 7 || dy == 7 || (dx == 5 && dy == 5)) return 1;
        return x == 1 || y == 1 ? 3 : 2;
    case PIPE:
    case RIM:
        if (id == PIPE && dx >= 7) return 0;
        if (dx >= (id == PIPE ? 6 : 7) || (id == RIM && dy == 7)) return 1;
        return x < 5 || (id == RIM && y == 1) ? 3 : x < 11 ? 2 : 1;
    case POLE:
        return dx > 1 ? 0 : x < 8 ? 3 : 1;
    case FLAG:
        if (dx <= 1) return x < 8 ? 3 : 1;
        return x < 7 && y >= 3 && y < 11 && x > dy - 2 ? (y == 3 ? 3 : 2) : 0;
    case CLOUD:
        if (phase == MEADOW) {
            if (square(x - 9) + square(y - 7) > 31 && square(x - 4) + square(y - 9) > 18 &&
                square(x - 12) + square(y - 9) > 14)
                return 0;
            return y > 10 ? 2 : 3;
        }
        if (phase == CAVERN) return dx * 2 + dy > 7 ? 0 : x < 8 ? 3 : 2;
        if (dx > 5 || (y < 6 && dx > y)) return 0;
        return dx == 5 || dx == 0 || y == 9 || y == 15 ? 1 : y < 10 ? 2 : 3;
    case SHRUB:
        if (phase == CAVERN) return dx + (15 - y) / 3 < 5 ? (x < 7 ? 3 : 2) : 0;
        if (phase == KEEP) return dx > 4 ? 0 : dx == 4 ? 1 : x == 5 ? 3 : 2;
        return dy + dx > 8 && y < 8 ? 0 : y < 5 + dx ? 3 : 2;
    case RIDGE:
    case SLOPE:
    case VALLEY: {
        int top = id == RIDGE ? 15 - x : id == SLOPE ? x : 0;
        if (phase == MEADOW) {
            if (y < top) return 0;
            if (id == VALLEY) return (x + 3 * y) % 23 == 0 ? 2 : 1;
            return y - top < 4 ? 2 : 1;
        }
        if (phase == CAVERN) {
            if (y < top || (x + y * 2) % 16 > 10) return 0;
            return (x + y * 2) % 16 == 0 ? 2 : 1;
        }
        if (id == VALLEY) return dx > 4 ? 0 : dx > 2 ? 1 : 2;
        return y > top || y < top - 4 ? 0 : 1;
    }
    case SPARK:
        return dx + dy < 4 && (!dx || !dy) ? 3 : 0;
    case COIN: {
        int w = phase == 0 ? 5 : phase == 2 ? 1 : 3;
        if (dx > w || dy > 6 || dx + dy > w + 4) return 0;
        if (dx == w || dy == 6 || dx + dy == w + 4) return 1;
        return x == 8 - w || y == 2 || (!dx && dy < 4) ? 3 : 2;
    }
    case GIFT:
    case BOX:
        if (dx == 7 || dy == 7) return 1;
        if (glyph('?', (x - 3) / 2, (y - 1) / 2)) return 1;
        return y == 1 || x == 1 || (x + y + 6 * phase) % 24 < 3 ? 3 : 2;
    case LAVA:
        if (y < 2 + ((x / 4 + phase) & 1)) return 3;
        return (x + 3 * y + 4 * phase) % 16 < 4 ? 2 : 1;
    default:
        return 0;
    }
}

static void metatile(int bank, int id, int count, int phase) {
    uint8_t tile[64];
    for (int n = 0; n < count; ++n) {
        for (int i = 0; i < 64; ++i) {
            int x = (n % 2) * 8 + i % 8, y = (n / 2) * 8 + i / 8;
            int ink;
            if (bank == 4) {
                int ch = sprite_pixel(id, x, y);
                ink = ch == '.' ? 0 : ch - '0';
            } else {
                ink = cell_pixel(id, x, y, phase);
            }
            tile[i] = (uint8_t)ink;
        }
        OK(fes_chr_set_tile(bank, id % 64 + n, tile, 64));
    }
}

void load_art(void) {
    uint8_t tile[64];
    for (int ch = 0; ch < 64; ++ch) {
        for (int i = 0; i < 64; ++i)
            tile[i] = (uint8_t)(glyph(ch + 32, i % 8 - 1, i / 8) ? 3 : 1);
        OK(fes_chr_set_tile(0, ch, tile, 64));
        for (int i = 0; i < 64; ++i) {
            if (ch == 63)
                tile[i] = i / 8 == 6 ? 2 : 1;
            else if (tile[i] == 3)
                tile[i] = 2;
        }
        OK(fes_chr_set_tile(3, ch, tile, 64));
    }
    for (int s = 0; s < 3; ++s)
        for (int id = AIR; id <= VALLEY; id += 4)
            metatile(8 + s, id, 4, s);
    for (int frame = 0; frame < 4; ++frame)
        for (int id = COIN; id <= GIFT; id += 4)
            metatile(12 + frame, id, 4, frame);
    /* The title temporarily uses both high BG slots. Nine unique 24px glyphs. */
    for (int n = 0; n < 9 * 9; ++n) {
        int ch = "SUPERFBO."[n / 9];
        for (int i = 0; i < 64; ++i) {
            int x = n % 3 * 8 + i % 8, y = n / 3 % 3 * 8 + i / 8;
            bool face = glyph(ch, x / 4, y / 3);
            bool edge = x >= 2 && y >= 2 && glyph(ch, (x - 2) / 4, (y - 2) / 3);
            tile[i] = (uint8_t)(face ? (y < 9 ? 3 : 2) : edge ? 1 : 0);
        }
        OK(fes_chr_set_tile(16 + n / 64, n % 64, tile, 64));
    }
    for (int id = RUN; id <= FIRE; id += 4)
        metatile(4, id, id == WINGS ? 2 : 4, 0);
    metatile(4, LIFT, 2, 0);
    metatile(4, STAR, 1, 0);
    OK(fes_chr_set_bg_table(0));
    OK(fes_chr_set_obj_table(1));
    OK(fes_bg_set_mirroring(FES_MIRROR_VERTICAL));
    OK(fes_pal_set_obj(0, 0x0f, 0x13, 0x30));
    OK(fes_pal_set_obj(1, 0x0f, 0x15, 0x38));
    OK(fes_pal_set_obj(2, 0x0f, 0x16, 0x30));
    OK(fes_pal_set_obj(3, 0x06, 0x27, 0x38));
}

void theme(int stage) {
    static const uint8_t colors[3][10] = {
        {0x21, 0x0b, 0x1a, 0x29, 0x07, 0x27, 0x38, 0x11, 0x31, 0x30},
        {0x0f, 0x01, 0x12, 0x2c, 0x07, 0x28, 0x38, 0x0c, 0x1c, 0x32},
        {0x02, 0x0f, 0x00, 0x10, 0x16, 0x27, 0x38, 0x0f, 0x04, 0x26}};
    const uint8_t* p = colors[stage];
    OK(fes_chr_map_1k(1, 8 + stage));
    OK(fes_pal_set_backdrop(p[0]));
    OK(fes_pal_set_bg(0, 0x0f, 0x28, 0x30));
    for (int n = 1; n <= 3; ++n)
        OK(fes_pal_set_bg(n, p[3 * n - 2], p[3 * n - 1], p[3 * n]));
}

void animate(int tick) { OK(fes_chr_map_1k(2, 12 + tick / 8 % 4)); }
