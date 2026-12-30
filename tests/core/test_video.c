/*
 * Video: API validation, CHR banks, and rendering. A second, deliberately naive renderer draws from
 * the debugger's view of the console. If it matches the real picture, then both the hardware
 * behavior and what the debugger reads back from it are right.
 */

#include "test_util.h"

/* ---- Reference renderer ---- */

/* Nametable of the 256x240 quadrant (qx, qy). */
static uint32_t reference_nametable(uint32_t mirroring, uint32_t qx, uint32_t qy) {
    return mirroring == FES_MIRROR_VERTICAL ? qx : mirroring == FES_MIRROR_HORIZONTAL ? qy : 0U;
}

static uint32_t chr_pixel(
    const uint8_t tables[2][FES_PATTERN_TABLE_TILES * FES_TILE_PIXELS],
    uint32_t table,
    uint32_t tile,
    uint32_t x,
    uint32_t y
) {
    return tables[table][tile * FES_TILE_PIXELS + y * 8U + x];
}

/* Draws the frame that `v` describes. Applies splits, but no callbacks. */
static void reference_render(
    const fes_debug_video_t* v,
    const uint8_t tables[2][FES_PATTERN_TABLE_TILES * FES_TILE_PIXELS],
    uint8_t* out,
    uint8_t* out_status
) {
    uint32_t scroll_x = v->scroll_x;
    uint32_t scroll_y = v->scroll_y;
    uint8_t status = 0U;
    for (uint32_t y = 0U; y < FES_SCREEN_HEIGHT; ++y) {
        for (size_t i = 0U; i < FES_RASTER_SPLIT_COUNT; ++i) {
            if (v->splits[i].active && v->splits[i].scanline == y) {
                scroll_x = v->splits[i].scroll_x;
                scroll_y = v->splits[i].scroll_y;
            }
        }
        /* The first eight sprites on the line are candidates. */
        const uint32_t height = v->tall_sprites ? 16U : 8U;
        uint32_t line_sprites[8];
        uint32_t line_count = 0U;
        for (uint32_t i = 0U; i < FES_SPRITE_COUNT; ++i) {
            if (y >= v->sprites[i].y && y < (uint32_t)v->sprites[i].y + height) {
                if (line_count == 8U) {
                    status |= FES_VIDEO_STATUS_SPRITE_OVERFLOW;
                    break;
                }
                line_sprites[line_count++] = i;
            }
        }
        for (uint32_t x = 0U; x < FES_SCREEN_WIDTH; ++x) {
            uint32_t bg = 0U;
            uint32_t bg_palette = 0U;
            if ((v->mask & FES_VIDEO_SHOW_BG) != 0U &&
                (x >= 8U || (v->mask & FES_VIDEO_CLIP_BG_LEFT) == 0U)) {
                const uint32_t wx = (scroll_x + x) % 512U;
                const uint32_t wy = (scroll_y + y) % 480U;
                const uint32_t nt = reference_nametable(v->mirroring, wx / 256U, wy / 240U);
                const uint32_t lx = wx % 256U;
                const uint32_t ly = wy % 240U;
                const uint32_t tile = v->tiles[nt][ly / 8U * 32U + lx / 8U];
                bg = chr_pixel(tables, v->bg_table, tile, lx % 8U, ly % 8U);
                bg_palette = v->attributes[nt][ly / 16U * 16U + lx / 16U];
            }
            uint32_t color = bg != 0U ? v->bg_palettes[bg_palette][bg] : v->backdrop;
            for (uint32_t n = 0U; n < line_count; ++n) {
                const fes_debug_sprite_t* s = &v->sprites[line_sprites[n]];
                if ((v->mask & FES_VIDEO_SHOW_SPRITES) == 0U || x < s->x || x >= s->x + 8U ||
                    (x < 8U && (v->mask & FES_VIDEO_CLIP_SPRITES_LEFT) != 0U)) {
                    continue;
                }
                uint32_t sx = x - s->x;
                uint32_t sy = y - s->y;
                sx = (s->flags & FES_SPRITE_FLIP_H) != 0U ? 7U - sx : sx;
                sy = (s->flags & FES_SPRITE_FLIP_V) != 0U ? height - 1U - sy : sy;
                const uint32_t pixel =
                    v->tall_sprites
                        ? chr_pixel(tables, s->tile & 1U, (s->tile & 0xFEU) + sy / 8U, sx, sy % 8U)
                        : chr_pixel(tables, v->obj_table, s->tile, sx, sy);
                if (pixel == 0U) {
                    continue;
                }
                if (line_sprites[n] == 0U && bg != 0U && x != 255U) {
                    status |= FES_VIDEO_STATUS_SPRITE0_HIT;
                }
                if (bg == 0U || (s->flags & FES_SPRITE_BEHIND_BG) == 0U) {
                    color = v->obj_palettes[s->palette][pixel];
                }
                break; /* The first opaque sprite hides the others, even from behind. */
            }
            out[y * FES_SCREEN_WIDTH + x] = (uint8_t)color;
        }
    }
    *out_status = status;
}

/* Whether the pattern tables in the PPU are those of the mapped banks. */
static bool matches_banks(
    const fes_console_t* console,
    const fes_debug_video_t* v,
    const uint8_t tables[2][FES_PATTERN_TABLE_TILES * FES_TILE_PIXELS]
) {
    for (uint32_t slot = 0U; slot < FES_CHR_SLOT_COUNT; ++slot) {
        uint8_t bank[FES_CHR_BANK_BYTES];
        REQUIRE(fes_debug_get_chr_bank(console, v->chr_slots[slot], bank));
        for (uint32_t tile = 0U; tile < FES_CHR_BANK_TILES; ++tile) {
            uint8_t pixels[FES_TILE_PIXELS];
            fes_chr_unpack_tile(bank + tile * FES_TILE_BYTES, pixels);
            const uint32_t index = slot % 4U * FES_CHR_BANK_TILES + tile;
            if (memcmp(tables[slot / 4U] + index * FES_TILE_PIXELS, pixels, sizeof(pixels)) != 0) {
                fprintf(stderr, "slot %u, tile %u is not that of its bank\n", slot, tile);
                return false;
            }
        }
    }
    return true;
}

/* Compares the last frame, which must not have changed any registers midway. */
static bool matches_reference(const fes_console_t* console) {
    static uint8_t tables[2][FES_PATTERN_TABLE_TILES * FES_TILE_PIXELS];
    static uint8_t expected[FES_SCREEN_WIDTH * FES_SCREEN_HEIGHT];
    static fes_debug_video_t v;
    uint8_t status;
    REQUIRE(fes_debug_get_video(console, &v));
    REQUIRE(fes_debug_get_pattern_table(console, 0U, tables[0]));
    REQUIRE(fes_debug_get_pattern_table(console, 1U, tables[1]));
    reference_render(&v, (const uint8_t(*)[FES_PATTERN_TABLE_TILES * FES_TILE_PIXELS])tables,
                     expected, &status);
    CHECK(matches_banks(
        console, &v, (const uint8_t(*)[FES_PATTERN_TABLE_TILES * FES_TILE_PIXELS])tables
    ));
    const uint8_t* actual = fes_get_framebuffer_indices(console);
    for (size_t i = 0U; i < sizeof(expected); ++i) {
        if (actual[i] != expected[i]) {
            fprintf(
                stderr, "pixel (%zu, %zu) is %u, expected %u\n", i % FES_SCREEN_WIDTH,
                i / FES_SCREEN_WIDTH, actual[i], expected[i]
            );
            return false;
        }
    }
    CHECK_INT(v.status, status);
    return true;
}

static uint32_t pixel_at(const fes_console_t* console, uint32_t x, uint32_t y) {
    return fes_get_framebuffer_indices(console)[y * FES_SCREEN_WIDTH + x];
}

/* ---- Cartridges ---- */

#define SOLID 0x1000 /* Address of four 2bpp tiles: solid colors 0..3. */

static void add_solid_tiles(wb_t* b) {
    uint8_t tiles[64];
    for (size_t i = 0U; i < 4U; ++i) {
        memset(tiles + 16U * i, (i & 1U) != 0U ? 0xFF : 0, 8U);
        memset(tiles + 16U * i + 8U, (i & 2U) != 0U ? 0xFF : 0, 8U);
    }
    wb_data(b, SOLID, tiles, sizeof(tiles));
}

/* Opens fes_init(). Tile n shows color n (n < 4); palette p maps color c to 16p + c, sprites +8. */
static void begin_init(wb_t* b) {
    wb_init(b);
    add_solid_tiles(b);
    (void)wb_func(b, "fes_init", "()");
    (void)API(b, "fes_chr_load_bank_2bpp", 0, SOLID, 64);
    (void)API(b, "fes_pal_set_backdrop", 0x3F);
    for (int p = 0; p < 4; ++p) {
        (void)API(b, "fes_pal_set_bg", p, 16 * p + 1, 16 * p + 2, 16 * p + 3);
        (void)API(b, "fes_pal_set_obj", p, 16 * p + 9, 16 * p + 10, 16 * p + 11);
    }
}

/* Loads the cartridge and runs one frame. */
static fes_console_t* run(wb_t* b) {
    fes_console_t* console = console_new(false);
    console_load(console, b);
    console_step(console, 1U);
    return console;
}

static void test_power_on(void) {
    wb_t b;
    wb_init(&b);
    wb_empty(&b, "fes_init");
    wb_empty(&b, "fes_update");
    fes_console_t* console = run(&b);
    static fes_debug_video_t v;
    CHECK(fes_debug_get_video(console, &v));
    CHECK_INT(v.mask, FES_VIDEO_SHOW_BG | FES_VIDEO_SHOW_SPRITES);
    CHECK_INT(v.mirroring, FES_MIRROR_HORIZONTAL);
    CHECK_INT(v.chr_bank_count, FES_CHR_BANK_COUNT);
    for (uint32_t i = 0U; i < FES_CHR_SLOT_COUNT; ++i) {
        CHECK_INT(v.chr_slots[i], i);
    }
    CHECK_INT(v.sprites[63].y, FES_SPRITE_HIDDEN_Y);
    CHECK(matches_reference(console));

    static uint8_t rgba[FES_SCREEN_HEIGHT * (FES_SCREEN_WIDTH * 4U + 16U)];
    const size_t stride = FES_SCREEN_WIDTH * 4U + 16U;
    memset(rgba, 0x55, sizeof(rgba));
    CHECK_INT(fes_convert_rgba8888(console, rgba, stride), FES_OK);
    const uint32_t rgb = fes_palette_rgb888[0];
    CHECK_INT(rgba[stride], rgb >> 16U);
    CHECK_INT(rgba[stride + 1U], (rgb >> 8U) & 0xFFU);
    CHECK_INT(rgba[stride + 2U], rgb & 0xFFU);
    CHECK_INT(rgba[stride + 3U], 0xFF);
    CHECK_INT(rgba[stride - 1U], 0x55);
    CHECK_INT(fes_convert_xrgb8888(console, rgba, stride), FES_OK);
    uint32_t xrgb;
    memcpy(&xrgb, rgba + stride, sizeof(xrgb));
    CHECK_INT(xrgb, rgb);
    CHECK_INT(fes_convert_rgba8888(console, rgba, 1023U), FES_ERR_BUFFER_TOO_SMALL);
    fes_destroy(console);
}

static void test_background(void) {
    wb_t b;
    begin_init(&b);
    (void)API(&b, "fes_bg_clear", 0, 1, 0);
    (void)API(&b, "fes_bg_clear", 1, 2, 3);
    (void)API(&b, "fes_bg_set_tile", 0, 0, 0, 0);
    (void)API(&b, "fes_bg_set_tile", 0, 31, 29, 3);
    (void)API(&b, "fes_bg_set_attr", 0, 1, 0, 2);
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    wb_if_frame(&b, 1);
    (void)API(&b, "fes_bg_set_scroll", -8, 480 + 236);
    wb_end(&b);
    wb_if_frame(&b, 2);
    (void)API(&b, "fes_bg_set_mirroring", 1);
    wb_end(&b);
    wb_if_frame(&b, 3);
    (void)API(&b, "fes_bg_set_mirroring", 2);
    wb_end(&b);
    wb_if_frame(&b, 4);
    (void)API(&b, "fes_video_set_mask", 0x01 | 0x04);
    wb_end(&b);
    wb_if_frame(&b, 5);
    (void)API(&b, "fes_video_set_mask", 0);
    wb_end(&b);
    wb_end(&b);
    fes_console_t* console = run(&b);
    CHECK_INT(pixel_at(console, 0U, 0U), 0x3F);
    CHECK_INT(pixel_at(console, 8U, 0U), 0x01);
    CHECK_INT(pixel_at(console, 16U, 15U), 0x21);
    CHECK_INT(pixel_at(console, 32U, 0U), 0x01);
    CHECK_INT(pixel_at(console, 255U, 239U), 0x03);
    CHECK(matches_reference(console));

    static fes_debug_video_t v;
    console_step(console, 1U); /* Scrolled to (504, 236), horizontal mirroring. */
    CHECK(fes_debug_get_video(console, &v));
    CHECK_INT(v.scroll_x, 504);
    CHECK_INT(v.scroll_y, 236);
    CHECK_INT(pixel_at(console, 0U, 0U), 0x03);  /* Last tile of nametable 0. */
    CHECK_INT(pixel_at(console, 0U, 4U), 0x32); /* Nametable 1 is below. */
    CHECK(matches_reference(console));
    console_step(console, 1U); /* Vertical: the left strip shows nametable 1. */
    CHECK_INT(pixel_at(console, 0U, 0U), 0x32);
    CHECK_INT(pixel_at(console, 8U, 4U), 0x3F);
    CHECK(matches_reference(console));
    console_step(console, 1U); /* Single. */
    CHECK_INT(pixel_at(console, 0U, 0U), 0x03);
    CHECK(matches_reference(console));
    console_step(console, 1U); /* Clipped on the left. */
    CHECK_INT(pixel_at(console, 0U, 0U), 0x3F);
    CHECK_INT(pixel_at(console, 8U, 5U), 0x3F);
    CHECK_INT(pixel_at(console, 16U, 5U), 0x01);
    CHECK(matches_reference(console));
    console_step(console, 1U); /* Off. */
    CHECK_INT(pixel_at(console, 100U, 100U), 0x3F);
    CHECK(matches_reference(console));
    fes_destroy(console);
}

static void test_chr_banks(void) {
    wb_t b;
    uint8_t indexed[64];
    uint8_t banks[4][FES_CHR_BANK_BYTES];
    for (size_t i = 0U; i < sizeof(indexed); ++i) {
        indexed[i] = (uint8_t)((i * 7U + i / 8U) % 4U);
    }
    for (size_t i = 0U; i < sizeof(banks); ++i) {
        banks[i / FES_CHR_BANK_BYTES][i % FES_CHR_BANK_BYTES] = (uint8_t)(i * 31U + i / 256U);
    }
    begin_init(&b);
    wb_data(&b, 0x2000U, indexed, sizeof(indexed));
    wb_data(&b, 0x3000U, banks, sizeof(banks));
    wb_data(&b, 0x2100U, "\x04", 1U);
    /* Four banks at once, the last ones of the pool. */
    const uint32_t load = API(&b, "fes_chr_load_bank_2bpp", 252, 0x3000, 4096);
    const uint32_t map4 = API(&b, "fes_chr_map_4k", 1, 252);
    const uint32_t map1 = API(&b, "fes_chr_map_1k", 3, 253);
    const uint32_t tile = API(&b, "fes_chr_set_tile", 253, 5, 0x2000, 64);
    const uint32_t indexed_load = API(&b, "fes_chr_load_bank_indexed", 100, 0x2000, 64);

    const uint32_t past_end = API(&b, "fes_chr_load_bank_2bpp", 253, 0x3000, 4096);
    const uint32_t bad_bank = API(&b, "fes_chr_load_bank_2bpp", 256, 0x3000, 16);
    const uint32_t negative = API(&b, "fes_chr_map_1k", 0, -1);
    const uint32_t bad_size = API(&b, "fes_chr_load_bank_2bpp", 0, 0x3000, 17);
    const uint32_t empty = API(&b, "fes_chr_load_bank_2bpp", 0, 0x3000, 0);
    const uint32_t bad_pixel = API(&b, "fes_chr_load_bank_indexed", 253, 0x2100, 64);
    const uint32_t bad_slot = API(&b, "fes_chr_map_1k", 8, 0);
    const uint32_t bad_map = API(&b, "fes_chr_map_1k", 0, 256);
    const uint32_t bad_map4 = API(&b, "fes_chr_map_4k", 0, 253);
    const uint32_t bad_table = API(&b, "fes_chr_map_4k", 2, 0);
    const uint32_t bad_tile = API(&b, "fes_chr_set_tile", 0, 64, 0x2000, 64);
    const uint32_t bad_tile_size = API(&b, "fes_chr_set_tile", 0, 0, 0x2000, 32);
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    for (int i = 0; i < 960; i += 7) {
        (void)API(&b, "fes_bg_set_tile", 0, i % 32, i / 32, i % 256);
    }
    (void)API(&b, "fes_chr_set_bg_table", 1);
    wb_end(&b);
    fes_console_t* console = run(&b);
    const uint32_t good[] = {load, map4, map1, tile, indexed_load};
    for (size_t i = 0U; i < sizeof(good) / sizeof(good[0]); ++i) {
        CHECK_INT(result(console, good[i]), FES_OK);
    }
    const uint32_t out_of_range[] = {
        past_end, bad_bank, negative, bad_pixel, bad_slot, bad_map, bad_map4, bad_table, bad_tile,
    };
    for (size_t i = 0U; i < sizeof(out_of_range) / sizeof(out_of_range[0]); ++i) {
        CHECK_INT(result(console, out_of_range[i]), FES_ERR_OUT_OF_RANGE);
    }
    CHECK_INT(result(console, bad_size), FES_ERR_INVALID_ARG);
    CHECK_INT(result(console, empty), FES_ERR_INVALID_ARG);
    CHECK_INT(result(console, bad_tile_size), FES_ERR_INVALID_ARG);

    static fes_debug_video_t v;
    CHECK(fes_debug_get_video(console, &v));
    static const uint32_t slots[8] = {0U, 1U, 2U, 253U, 252U, 253U, 254U, 255U};
    CHECK(memcmp(v.chr_slots, slots, sizeof(slots)) == 0);

    /* Writing a mapped bank updates every slot that shows it. */
    static uint8_t table[FES_PATTERN_TABLE_TILES * FES_TILE_PIXELS];
    CHECK(fes_debug_get_pattern_table(console, 0U, table));
    CHECK(memcmp(table + (192U + 5U) * 64U, indexed, 64U) == 0);
    CHECK(fes_debug_get_pattern_table(console, 1U, table));
    CHECK(memcmp(table + (64U + 5U) * 64U, indexed, 64U) == 0);
    uint8_t bank[FES_CHR_BANK_BYTES];
    CHECK(fes_debug_get_chr_bank(console, 252U, bank));
    CHECK(memcmp(bank, banks[0], sizeof(bank)) == 0);
    CHECK(fes_debug_get_chr_bank(console, 100U, bank));
    uint8_t pixels[64];
    fes_chr_unpack_tile(bank, pixels);
    CHECK(memcmp(pixels, indexed, sizeof(pixels)) == 0);
    CHECK(!fes_debug_get_chr_bank(console, 256U, bank));
    CHECK(matches_reference(console));
    fes_destroy(console);

    /* Developer mode grows the pool on demand. */
    begin_init(&b);
    const uint32_t far = API(&b, "fes_chr_load_bank_2bpp", 1000, SOLID, 64);
    const uint32_t far_map = API(&b, "fes_chr_map_1k", 0, 1000);
    const uint32_t too_far = API(&b, "fes_chr_map_1k", 0, INT32_MAX);
    (void)API(&b, "fes_bg_clear", 0, 3, 0);
    wb_end(&b);
    wb_empty(&b, "fes_update");
    console = console_new(true);
    console_load(console, &b);
    console_step(console, 1U);
    CHECK_INT(result(console, far), FES_OK);
    CHECK_INT(result(console, far_map), FES_OK);
    CHECK_INT(result(console, too_far), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(pixel_at(console, 0U, 0U), 0x03);
    CHECK(fes_debug_get_video(console, &v));
    CHECK_INT(v.chr_bank_count, 1001);
    CHECK(matches_reference(console));
    fes_destroy(console);
}

static void test_sprites(void) {
    wb_t b;
    begin_init(&b);
    (void)API(&b, "fes_bg_set_tile", 0, 2, 2, 1);               /* (16..23, 16..23) */
    (void)API(&b, "fes_spr_set", 0, 20, 12, 1, 0, 0);          /* Overlaps it: hit at y = 16. */
    (void)API(&b, "fes_spr_set", 1, 24, 12, 2, 1, 0);          /* Under sprite 0. */
    (void)API(&b, "fes_spr_set", 2, 16, 20, 3, 2, 1);          /* Behind the background. */
    (void)API(&b, "fes_spr_set", 3, 252, 236, 1, 3, 0);        /* Cut by the corner. */
    for (int i = 0; i < 9; ++i) {
        (void)API(&b, "fes_spr_set", 10 + i, 100 + 9 * i, 100, 1, 0, 0);
    }
    const uint32_t bad_flags = API(&b, "fes_spr_set", 0, 0, 0, 0, 0, 8);
    const uint32_t bad_index = API(&b, "fes_spr_set", 64, 0, 0, 0, 0, 0);
    const uint32_t bad_x = API(&b, "fes_spr_set", 0, -1, 0, 0, 0, 0);
    const uint32_t bad_tile = API(&b, "fes_spr_set", 0, 0, 0, 256, 0, 0);
    const uint32_t bad_palette = API(&b, "fes_spr_set", 0, 0, 0, 0, 4, 0);
    const uint32_t bad_mode = API(&b, "fes_spr_set_mode", 2);
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    const uint32_t status = API0(&b, "fes_video_get_status");
    wb_if_frame(&b, 1);
    (void)API(&b, "fes_spr_hide", 0);
    (void)API(&b, "fes_spr_hide", 18);
    wb_end(&b);
    wb_if_frame(&b, 2);
    (void)API0(&b, "fes_spr_clear_all");
    wb_end(&b);
    wb_end(&b);
    fes_console_t* console = run(&b);
    CHECK_INT(result(console, bad_flags), FES_ERR_INVALID_ARG);
    CHECK_INT(result(console, bad_index), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(result(console, bad_x), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(result(console, bad_tile), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(result(console, bad_palette), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(result(console, bad_mode), FES_ERR_INVALID_ARG);

    CHECK_INT(result(console, status), 0); /* Before the first frame. */
    CHECK_INT(pixel_at(console, 20U, 12U), 0x09);
    CHECK_INT(pixel_at(console, 27U, 12U), 0x09);
    CHECK_INT(pixel_at(console, 28U, 12U), 0x1A);
    CHECK_INT(pixel_at(console, 16U, 20U), 0x01); /* Background in front. */
    CHECK_INT(pixel_at(console, 16U, 24U), 0x2B); /* No background here. */
    CHECK_INT(pixel_at(console, 255U, 239U), 0x39);
    CHECK_INT(pixel_at(console, 163U, 100U), 0x09); /* Eighth sprite. */
    CHECK_INT(pixel_at(console, 172U, 100U), 0x3F); /* The ninth is dropped. */
    CHECK(matches_reference(console));
    static fes_debug_video_t v;
    CHECK(fes_debug_get_video(console, &v));
    CHECK_INT(v.status, FES_VIDEO_STATUS_SPRITE0_HIT | FES_VIDEO_STATUS_SPRITE_OVERFLOW);

    console_step(console, 1U);
    CHECK_INT(result(console, status), 3); /* Status of the frame before. */
    CHECK_INT(pixel_at(console, 20U, 12U), 0x3F);
    CHECK(matches_reference(console));
    console_step(console, 1U);
    CHECK_INT(result(console, status), 0);
    CHECK_INT(pixel_at(console, 100U, 100U), 0x3F);
    CHECK(matches_reference(console));
    fes_destroy(console);
}

/* Random scenes: every register gets arbitrary valid values, in several frames per cartridge. */
static void test_random_scenes(void) {
    uint32_t random = 0xCAFEF00DU;
/* At most one PICK per call: the order in which arguments are evaluated is unspecified. */
#define PICK(n) ((int)(test_random(&random) % (uint32_t)(n)))
    for (int scene = 0; scene < 12; ++scene) {
        wb_t b;
        wb_init(&b);
        uint8_t noise[8192];
        for (size_t i = 0U; i < sizeof(noise); ++i) {
            /* Many transparent pixels, so that layers show through. */
            noise[i] = (uint8_t)test_random(&random);
            noise[i] = (uint8_t)(noise[i] & test_random(&random));
        }
        wb_data(&b, 0x2000U, noise, sizeof(noise));
        uint8_t attributes[240];
        for (size_t i = 0U; i < sizeof(attributes); ++i) {
            attributes[i] = (uint8_t)PICK(4);
        }
        wb_data(&b, 0x1000U, attributes, sizeof(attributes));
        (void)wb_func(&b, "fes_init", "()");
        (void)API(&b, "fes_chr_load_bank_2bpp", 20, 0x2000, 8192);
        for (int nt = 0; nt < 2; ++nt) {
            (void)API(&b, "fes_bg_write_tiles", nt, 0x2000 + 1000 * nt, 960);
            (void)API(&b, "fes_bg_write_attrs", nt, 0x1000, 240);
        }
        wb_end(&b);
        (void)wb_func(&b, "fes_update", "()");
        for (int frame = 0; frame < 4; ++frame) {
            wb_if_frame(&b, frame);
            (void)API(&b, "fes_pal_set_backdrop", PICK(64));
            for (int p = 0; p < 8; ++p) {
                int colors[3];
                for (size_t i = 0U; i < 3U; ++i) {
                    colors[i] = PICK(64);
                }
                (void)API(
                    &b, p < 4 ? "fes_pal_set_bg" : "fes_pal_set_obj", p % 4, colors[0], colors[1],
                    colors[2]
                );
            }
            (void)API(&b, "fes_video_set_mask", frame == 0 ? 3 : PICK(16));
            (void)API(&b, "fes_bg_set_mirroring", PICK(3));
            const int scroll_x = PICK(512);
            const int scroll_y = PICK(480);
            (void)API(&b, "fes_bg_set_scroll", scroll_x, scroll_y);
            (void)API(&b, "fes_chr_set_bg_table", PICK(2));
            (void)API(&b, "fes_chr_set_obj_table", PICK(2));
            (void)API(&b, "fes_spr_set_mode", PICK(2));
            for (int slot = 0; slot < 8; ++slot) {
                (void)API(&b, "fes_chr_map_1k", slot, 20 + PICK(8));
                const int scanline = PICK(241) - 1;
                const int split_x = PICK(512);
                const int split_y = PICK(480);
                (void)API(&b, "fes_raster_set_split", slot, scanline, split_x, split_y);
            }
            for (int i = 0; i < 64; ++i) {
                const int x = PICK(270);
                const int y = PICK(250);
                const int tile = PICK(256);
                const int palette = PICK(4);
                const int flags = PICK(8);
                (void)API(&b, "fes_spr_set", i, x, y, tile, palette, flags);
            }
            wb_end(&b);
        }
        wb_end(&b);
        /* The results are not needed and would run out of their page. */
        fes_console_t* console = console_new(false);
        b.min_pages = 2U;
        console_load(console, &b);
        for (int frame = 0; frame < 4; ++frame) {
            console_step(console, 1U);
            CHECK(matches_reference(console));
        }
        fes_destroy(console);
    }
#undef PICK
}

static void test_splits(void) {
    wb_t b;
    begin_init(&b);
    (void)API(&b, "fes_bg_clear", 0, 1, 0);
    (void)API(&b, "fes_bg_clear", 1, 2, 0);
    (void)API(&b, "fes_bg_set_mirroring", 1);
    (void)API(&b, "fes_raster_set_split", 0, 32, 256, 0);
    (void)API(&b, "fes_raster_set_split", 7, 200, 0, 0);
    const uint32_t bad_slot = API(&b, "fes_raster_set_split", 8, 0, 0, 0);
    const uint32_t bad_line = API(&b, "fes_raster_set_split", 0, 240, 0, 0);
    /* Watching needs the matching export. */
    const uint32_t no_export = API(&b, "fes_raster_watch_scanline", 0, 1);
    const uint32_t no_export0 = API(&b, "fes_raster_watch_sprite0", 1);
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    wb_if_frame(&b, 2);
    (void)API(&b, "fes_raster_set_split", 0, -1, 0, 0);
    wb_end(&b);
    wb_if_frame(&b, 3);
    (void)API(&b, "fes_raster_set_split", 0, 32, 256, 0);
    (void)API0(&b, "fes_raster_clear");
    wb_end(&b);
    wb_end(&b);
    fes_console_t* console = run(&b);
    CHECK_INT(result(console, bad_slot), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(result(console, bad_line), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(result(console, no_export), FES_ERR_UNSUPPORTED);
    CHECK_INT(result(console, no_export0), FES_ERR_UNSUPPORTED);
    for (int frame = 0; frame < 2; ++frame) {
        /* The second frame starts from the base scroll again. */
        CHECK_INT(pixel_at(console, 0U, 31U), 0x01);
        CHECK_INT(pixel_at(console, 0U, 32U), 0x02);
        CHECK_INT(pixel_at(console, 0U, 199U), 0x02);
        CHECK_INT(pixel_at(console, 0U, 200U), 0x01);
        CHECK(matches_reference(console));
        console_step(console, 1U);
    }
    CHECK_INT(pixel_at(console, 0U, 32U), 0x01);
    CHECK(matches_reference(console));
    console_step(console, 1U);
    CHECK_INT(pixel_at(console, 0U, 32U), 0x01);
    CHECK(matches_reference(console));
    fes_destroy(console);
}

static void test_raster_callbacks(void) {
    wb_t b;
    begin_init(&b);
    (void)API(&b, "fes_chr_load_bank_2bpp", 9, SOLID + 16, 48); /* Tile n shows color n + 1. */
    (void)API(&b, "fes_bg_clear", 0, 1, 0);
    (void)API(&b, "fes_spr_set", 0, 50, 60, 1, 0, 0);
    const uint32_t watch = API(&b, "fes_raster_watch_scanline", 100, 1);
    (void)API(&b, "fes_raster_watch_scanline", 101, 1);
    (void)API(&b, "fes_raster_watch_scanline", 101, 0);
    (void)API(&b, "fes_raster_watch_scanline", 150, 1);
    const uint32_t watch0 = API(&b, "fes_raster_watch_sprite0", 1);
    const uint32_t bad_line = API(&b, "fes_raster_watch_scanline", 240, 1);
    wb_end(&b);

    (void)wb_func(&b, "fes_update", "()");
    (void)API(&b, "fes_pal_set_bg", 0, 1, 2, 3);
    (void)API(&b, "fes_chr_map_1k", 0, 0);
    wb_end(&b);

    /* Records its arguments, switches a bank, and tries forbidden functions. */
    (void)wb_func(&b, "fes_on_scanline", "(i)");
    wb_increment(&b, 0U);
    wb_const(&b, 4);
    wb_const(&b, 4);
    wb_load(&b);
    wb_local_get(&b, 0U);
    wb_op(&b, 0x6AU);
    wb_store(&b);
    const uint32_t map = API(&b, "fes_chr_map_1k", 0, 9);
    static const char* const forbidden[] = {
        "fes_bg_set_mirroring", "fes_spr_hide", "fes_spr_set_mode", "fes_raster_watch_sprite0",
        "fes_sfx_stop", "fes_apu_release", "fes_apu_dmc_level",
    };
    enum { FORBIDDEN = sizeof(forbidden) / sizeof(forbidden[0]) };
    uint32_t denied[FORBIDDEN];
    for (size_t i = 0U; i < FORBIDDEN; ++i) {
        denied[i] = API(&b, forbidden[i], 0);
    }
    const uint32_t save = API(&b, "fes_save_write", 0, 0, 1);
    const uint32_t commit = API0(&b, "fes_save_commit");
    (void)API0(&b, "fes_raster_clear"); /* No result; must be ignored. */
    const uint32_t frame = API0(&b, "fes_frame_count");
    wb_end(&b);

    (void)wb_func(&b, "fes_on_sprite0_hit", "(ii)");
    wb_increment(&b, 8U);
    wb_const(&b, 12);
    wb_local_get(&b, 0U);
    wb_store(&b);
    wb_const(&b, 16);
    wb_local_get(&b, 1U);
    wb_store(&b);
    (void)API(&b, "fes_pal_set_bg", 0, 33, 34, 35);
    wb_end(&b);

    fes_console_t* console = run(&b);
    CHECK_INT(result(console, watch), FES_OK);
    CHECK_INT(result(console, watch0), FES_OK);
    CHECK_INT(result(console, bad_line), FES_ERR_OUT_OF_RANGE);
    for (int i = 1; i <= 2; ++i) {
        CHECK_INT(peek(console, 0U), 2 * i);   /* Lines 100 and 150 only. */
        CHECK_INT(peek(console, 4U), 250 * i);
        CHECK_INT(peek(console, 8U), i);
        CHECK_INT(peek(console, 12U), 50);
        CHECK_INT(peek(console, 16U), 60);
        CHECK_INT(pixel_at(console, 0U, 60U), 1);    /* The line of the hit is unaffected. */
        CHECK_INT(pixel_at(console, 0U, 61U), 33);   /* New palette. */
        CHECK_INT(pixel_at(console, 0U, 99U), 33);
        CHECK_INT(pixel_at(console, 0U, 100U), 34);  /* New bank. */
        console_step(console, 1U);
    }
    CHECK_INT(result(console, map), FES_OK);
    for (size_t i = 0U; i < FORBIDDEN; ++i) {
        CHECK_INT(result(console, denied[i]), FES_ERR_BAD_CONTEXT);
    }
    CHECK_INT(result(console, save), FES_ERR_BAD_CONTEXT);
    CHECK_INT(result(console, commit), FES_ERR_BAD_CONTEXT);
    CHECK_INT(result(console, frame), 2);
    fes_destroy(console);

    /* All lines at once, and a crash in the middle of the picture. */
    wb_init(&b);
    (void)wb_func(&b, "fes_init", "()");
    (void)API(&b, "fes_raster_watch_scanline", -1, 1);
    wb_end(&b);
    wb_empty(&b, "fes_update");
    (void)wb_func(&b, "fes_on_scanline", "(i)");
    wb_increment(&b, 0U);
    wb_const(&b, 0);
    wb_load(&b);
    wb_const(&b, 240 + 7);
    wb_op(&b, 0x46U);
    wb_op(&b, 0x04U);
    wb_op(&b, 0x40U);
    wb_op(&b, WB_UNREACHABLE);
    wb_end(&b);
    wb_end(&b);
    console = run(&b);
    CHECK_INT(peek(console, 0U), 240);
    CHECK_INT(fes_step_frame(console), FES_ERR_TRAP);
    CHECK(strstr(fes_get_last_error(console), "fes_on_scanline") != NULL);
    CHECK_INT(peek(console, 0U), 247); /* No calls after the crash. */
    CHECK_INT(fes_get_frame_count(console), 1);
    fes_destroy(console);
}

/* Uploads that start or end inside a bank, and banks that several slots show at once. */
static void test_partial_uploads(void) {
    wb_t b;
    uint8_t noise[3U * FES_CHR_BANK_BYTES];
    uint32_t random = 99U;
    for (size_t i = 0U; i < sizeof(noise); ++i) {
        noise[i] = (uint8_t)test_random(&random);
    }
    wb_init(&b);
    wb_data(&b, 0x3000U, noise, sizeof(noise));
    (void)wb_func(&b, "fes_init", "()");
    static const int banks[8] = {20, 21, 20, 22, 21, 21, 23, 20};
    for (int slot = 0; slot < 8; ++slot) {
        (void)API(&b, "fes_chr_map_1k", slot, banks[slot]);
    }
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    wb_if_frame(&b, 0); /* Bank 20 and 6 tiles of bank 21. */
    (void)API(&b, "fes_chr_load_bank_2bpp", 20, 0x3000, 70 * 16);
    wb_end(&b);
    wb_if_frame(&b, 1); /* The last tile of a bank, and one that no slot shows. */
    (void)API(&b, "fes_chr_set_tile", 21, 63, 0x3123, 16);
    (void)API(&b, "fes_chr_set_tile", 24, 0, 0x3123, 16);
    wb_end(&b);
    wb_if_frame(&b, 2); /* From a bank that is not shown into one that is. */
    (void)API(&b, "fes_chr_load_bank_2bpp", 19, 0x3400, 65 * 16);
    wb_end(&b);
    wb_if_frame(&b, 3); /* Everything moves by one bank. */
    (void)API(&b, "fes_chr_map_4k", 0, 20);
    (void)API(&b, "fes_chr_map_4k", 1, 21);
    wb_end(&b);
    wb_end(&b);
    fes_console_t* console = console_new(false);
    console_load(console, &b);

    static uint8_t table[FES_PATTERN_TABLE_TILES * FES_TILE_PIXELS];
    uint8_t pixels[FES_TILE_PIXELS];
    console_step(console, 1U);
    CHECK(matches_reference(console));
    CHECK(fes_debug_get_pattern_table(console, 1U, table));
    fes_chr_unpack_tile(noise + 69U * FES_TILE_BYTES, pixels);
    CHECK(memcmp(table + 5U * FES_TILE_PIXELS, pixels, sizeof(pixels)) == 0);
    memset(pixels, 0, sizeof(pixels));
    CHECK(memcmp(table + 6U * FES_TILE_PIXELS, pixels, sizeof(pixels)) == 0);
    console_step(console, 1U);
    CHECK(matches_reference(console));
    CHECK(fes_debug_get_pattern_table(console, 0U, table));
    fes_chr_unpack_tile(noise + 0x123U, pixels);
    CHECK(memcmp(table + 127U * FES_TILE_PIXELS, pixels, sizeof(pixels)) == 0);
    console_step(console, 1U);
    CHECK(matches_reference(console));
    CHECK(fes_debug_get_pattern_table(console, 0U, table));
    fes_chr_unpack_tile(noise + 0x400U + 64U * FES_TILE_BYTES, pixels);
    CHECK(memcmp(table, pixels, sizeof(pixels)) == 0);
    console_step(console, 1U);
    CHECK(matches_reference(console));
    CHECK(!fes_debug_get_pattern_table(console, 2U, table));
    CHECK(!fes_debug_get_pattern_table(NULL, 0U, table));
    fes_destroy(console);
}

/*
 * Each call of fes_update() uploads half of `bank` (512 bytes) `calls` times. With `aliased`, all slots
 * show bank 0.
 */
static fes_console_t* upload_console(int32_t bank, int32_t calls, bool aliased) {
    wb_t b;
    wb_init(&b);
    b.global_count = 1U;
    (void)wb_func(&b, "fes_init", "()");
    for (int slot = 0; aliased && slot < (int)FES_CHR_SLOT_COUNT; ++slot) {
        (void)API(&b, "fes_chr_map_1k", slot, 0);
    }
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    wb_const(&b, 0);
    wb_global_set(&b, 0U);
    wb_op(&b, 0x03U); /* loop */
    wb_op(&b, 0x40U);
    wb_const(&b, bank);
    wb_const(&b, SOLID);
    wb_const(&b, 32 * (int32_t)FES_TILE_BYTES);
    wb_call(&b, "fes_chr_load_bank_2bpp");
    wb_op(&b, WB_DROP);
    wb_global_get(&b, 0U);
    wb_const(&b, 1);
    wb_op(&b, 0x6AU); /* i32.add */
    wb_global_set(&b, 0U);
    wb_global_get(&b, 0U);
    wb_const(&b, calls);
    wb_op(&b, 0x48U); /* i32.lt_s */
    wb_op(&b, 0x0DU); /* br_if 0 */
    wb_op(&b, 0x00U);
    wb_op(&b, WB_END);
    wb_end(&b);
    fes_console_t* console = console_new(false);
    console_load(console, &b);
    return console;
}

/* What an upload sends to the PPU counts as host work, once for every slot that shows the bank. */
static void test_upload_limit(void) {
    /* 512 bytes read and 8 * 32 tiles of 64 pixels sent: 3971 calls stay below 64 MiB. */
    enum { CALLS = 64 * 1024 * 1024 / (512 + 8 * 32 * 64) };
    fes_console_t* console = upload_console(0, CALLS, true);
    console_step(console, 2U); /* The count starts again in every frame. */
    fes_destroy(console);

    console = upload_console(0, CALLS + 1, true);
    CHECK_INT(fes_step_frame(console), FES_ERR_TRAP);
    CHECK(strstr(fes_get_last_error(console), "host work limit exceeded") != NULL);
    fes_destroy(console);

    /* The same calls are cheap if one slot shows the bank, or none. */
    for (int32_t bank = 0; bank <= 8; bank += 8) {
        console = upload_console(bank, CALLS + 1, false);
        console_step(console, 1U);
        fes_destroy(console);
    }
}

/* Every register that the debugger shows, against what the cartridge wrote. */
static void test_inspection(void) {
    wb_t b;
    wb_init(&b);
    uint8_t tiles[960];
    uint8_t attributes[240];
    for (size_t i = 0U; i < sizeof(tiles); ++i) {
        tiles[i] = (uint8_t)(i * 7U);
    }
    for (size_t i = 0U; i < sizeof(attributes); ++i) {
        attributes[i] = (uint8_t)(i % 4U);
    }
    wb_data(&b, 0x1000U, tiles, sizeof(tiles));
    wb_data(&b, 0x1400U, attributes, sizeof(attributes));
    (void)wb_func(&b, "fes_init", "()");
    (void)API(&b, "fes_pal_set_backdrop", 0x21);
    (void)API(&b, "fes_pal_set_bg", 2, 5, 6, 7);
    (void)API(&b, "fes_pal_set_obj", 3, 40, 41, 63);
    (void)API(&b, "fes_video_set_mask", 0x0D);
    (void)API(&b, "fes_bg_set_mirroring", 2);
    (void)API(&b, "fes_bg_set_scroll", 300, 470);
    (void)API(&b, "fes_chr_set_bg_table", 1);
    (void)API(&b, "fes_chr_set_obj_table", 1);
    (void)API(&b, "fes_spr_set_mode", 1);
    (void)API(&b, "fes_bg_write_tiles", 1, 0x1000, 960);
    (void)API(&b, "fes_bg_write_attrs", 1, 0x1400, 240);
    (void)API(&b, "fes_bg_set_tile", 0, 31, 29, 255);
    (void)API(&b, "fes_bg_set_attr", 0, 15, 14, 3);
    (void)API(&b, "fes_raster_set_split", 3, 77, 12, 34);
    (void)API(&b, "fes_spr_set", 5, 300, 200, 254, 2, 5);
    (void)API(&b, "fes_spr_set", 63, 1, 2, 3, 1, 2);
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    wb_if_frame(&b, 1);
    (void)API(&b, "fes_spr_hide", 5);
    wb_end(&b);
    wb_if_frame(&b, 2);
    (void)API0(&b, "fes_spr_clear_all");
    wb_end(&b);
    wb_end(&b);
    fes_console_t* console = run(&b);

    static fes_debug_video_t v;
    memset(&v, 0xFF, sizeof(v));
    CHECK(!fes_debug_get_video(NULL, &v));
    CHECK(!fes_debug_get_video(console, NULL));
    CHECK(fes_debug_get_video(console, &v));
    CHECK_INT(v.backdrop, 0x21);
    static const uint8_t bg[4] = {0U, 5U, 6U, 7U};
    static const uint8_t obj[4] = {0U, 40U, 41U, 63U};
    static const uint8_t black[4] = {0U};
    CHECK(memcmp(v.bg_palettes[2], bg, sizeof(bg)) == 0);
    CHECK(memcmp(v.bg_palettes[3], black, sizeof(black)) == 0);
    CHECK(memcmp(v.obj_palettes[3], obj, sizeof(obj)) == 0);
    CHECK(memcmp(v.obj_palettes[2], black, sizeof(black)) == 0);
    CHECK_INT(v.mask, 0x0D);
    CHECK_INT(v.status, 0);
    CHECK_INT(v.mirroring, FES_MIRROR_SINGLE);
    CHECK_INT(v.scroll_x, 300); /* Not where the split has left it. */
    CHECK_INT(v.scroll_y, 470);
    CHECK_INT(v.bg_table, 1);
    CHECK_INT(v.obj_table, 1);
    CHECK(v.tall_sprites);
    CHECK(memcmp(v.tiles[1], tiles, sizeof(tiles)) == 0);
    CHECK(memcmp(v.attributes[1], attributes, sizeof(attributes)) == 0);
    CHECK_INT(v.tiles[0][959], 255);
    CHECK_INT(v.tiles[0][958], 0);
    CHECK_INT(v.attributes[0][239], 3);
    CHECK(v.splits[3].active && !v.splits[2].active);
    CHECK_INT(v.splits[3].scanline, 77);
    CHECK_INT(v.sprites[5].x, 300);
    CHECK_INT(v.sprites[5].y, 200);
    CHECK_INT(v.sprites[63].flags, FES_SPRITE_FLIP_H);
    CHECK_INT(v.sprites[4].y, FES_SPRITE_HIDDEN_Y);

    console_step(console, 1U); /* Hiding only moves the sprite. */
    CHECK(fes_debug_get_video(console, &v));
    CHECK_INT(v.sprites[5].y, FES_SPRITE_HIDDEN_Y);
    CHECK_INT(v.sprites[5].x, 300);
    CHECK_INT(v.sprites[5].tile, 254);
    CHECK_INT(v.sprites[5].palette, 2);
    CHECK_INT(v.sprites[5].flags, FES_SPRITE_BEHIND_BG | FES_SPRITE_FLIP_V);
    CHECK_INT(v.sprites[63].y, 2);
    console_step(console, 1U); /* Clearing forgets everything. */
    CHECK(fes_debug_get_video(console, &v));
    CHECK_INT(v.sprites[5].x, 0);
    CHECK_INT(v.sprites[5].tile, 0);
    CHECK_INT(v.sprites[63].y, FES_SPRITE_HIDDEN_Y);

    /* A reset restores every register, whatever the cartridge left behind. */
    wb_t empty;
    wb_init(&empty);
    wb_empty(&empty, "fes_init");
    wb_empty(&empty, "fes_update");
    fes_console_t* fresh = run(&empty);
    static fes_debug_video_t power_on;
    CHECK(fes_debug_get_video(fresh, &power_on));
    fes_unload_cartridge(console);
    CHECK(fes_debug_get_video(console, &v));
    CHECK(memcmp(&v, &power_on, sizeof(v)) == 0); /* Both are cleared first, padding included. */
    fes_destroy(fresh);
    fes_destroy(console);
}

/* What the debugger sees when the cartridge logs a message in the middle of the picture. */
typedef struct midframe {
    fes_console_t* console;
    int count;
    fes_debug_video_t video;
} midframe_t;

static void on_midframe_log(const char* text, size_t length, void* user_data) {
    (void)text;
    (void)length;
    midframe_t* m = (midframe_t*)user_data;
    ++m->count;
    CHECK(fes_debug_get_video(m->console, &m->video));
}

static void test_raster_inspection(void) {
    wb_t b;
    begin_init(&b);
    (void)API(&b, "fes_bg_clear", 0, 1, 0);
    (void)API(&b, "fes_spr_set", 0, 50, 60, 1, 0, 0);
    (void)API(&b, "fes_bg_set_scroll", 8, 0);
    (void)API(&b, "fes_raster_set_split", 0, 32, 16, 0);
    (void)API(&b, "fes_raster_watch_scanline", 100, 1);
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    const uint32_t before = API0(&b, "fes_video_get_status");
    wb_if_frame(&b, 2);
    (void)API(&b, "fes_video_set_mask", FES_VIDEO_SHOW_SPRITES);
    wb_end(&b);
    wb_end(&b);
    (void)wb_func(&b, "fes_on_scanline", "(i)");
    const uint32_t during = API0(&b, "fes_video_get_status");
    (void)API(&b, "fes_pal_set_bg", 0, 33, 34, 35);
    (void)API(&b, "fes_chr_map_1k", 7, 0);
    wb_const(&b, 0);
    wb_const(&b, 0);
    wb_call(&b, "fes_log");
    wb_end(&b);

    static midframe_t m;
    memset(&m, 0, sizeof(m));
    fes_config_t config;
    memset(&config, 0, sizeof(config));
    config.callbacks.on_log = on_midframe_log;
    config.callbacks.user_data = &m;
    fes_console_t* console = NULL;
    REQUIRE(fes_create(&config, &console) == FES_OK);
    m.console = console;
    console_load(console, &b);

    /* The cartridge always gets the status of the last complete frame, even while drawing. */
    static const int hits[] = {1, 1, 0, 0};
    for (int frame = 0; frame < 4; ++frame) {
        console_step(console, 1U);
        const int last = frame == 0 ? 0 : hits[frame - 1];
        CHECK_INT(result(console, before), last);
        CHECK_INT(result(console, during), last);
        CHECK_INT(m.count, frame + 1);
        /* The debugger sees the frame in progress: the hit was on line 60. */
        CHECK_INT(m.video.status, hits[frame]);
        CHECK_INT(m.video.bg_palettes[0][1], 33);
        CHECK_INT(m.video.chr_slots[7], 0);
        CHECK_INT(m.video.scroll_x, 8);
        static fes_debug_video_t v;
        CHECK(fes_debug_get_video(console, &v));
        CHECK_INT(v.status, hits[frame]);
        CHECK_INT(v.bg_palettes[0][3], 35); /* Carried over to the next frame. */
        CHECK_INT(v.scroll_x, 8);
    }
    static uint8_t tables[2][FES_PATTERN_TABLE_TILES * FES_TILE_PIXELS];
    CHECK(fes_debug_get_pattern_table(console, 0U, tables[0]));
    CHECK(fes_debug_get_pattern_table(console, 1U, tables[1]));
    CHECK(memcmp(tables[0], tables[1] + 192U * FES_TILE_PIXELS, 64U * FES_TILE_PIXELS) == 0);
    fes_destroy(console);
}

/* All callbacks of a frame see the same status, including the one that runs after the picture. */
static void test_status_in_callbacks(void) {
    wb_t b;
    begin_init(&b);
    (void)API(&b, "fes_bg_clear", 0, 1, 0);
    (void)API(&b, "fes_spr_set", 0, 50, 60, 1, 0, 0);
    (void)API(&b, "fes_raster_watch_scanline", 100, 1);
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    const uint32_t in_update = API0(&b, "fes_video_get_status");
    (void)API(&b, "fes_apu_dmc_play", 54, 0, 17, 2); /* Ends within the frame. */
    static const int hits[] = {1, 0, 0, 1, 1, 0};
    enum { FRAMES = sizeof(hits) / sizeof(hits[0]) };
    for (int frame = 0; frame < FRAMES; ++frame) {
        wb_if_frame(&b, frame); /* Without a background there is no hit. */
        (void)API(
            &b, "fes_video_set_mask", FES_VIDEO_SHOW_SPRITES | (hits[frame] ? FES_VIDEO_SHOW_BG : 0)
        );
        wb_end(&b);
    }
    wb_end(&b);
    (void)wb_func(&b, "fes_on_scanline", "(i)");
    const uint32_t in_scanline = API0(&b, "fes_video_get_status");
    wb_end(&b);
    (void)wb_func(&b, "fes_on_dmc_finish", "()");
    wb_increment(&b, 0U);
    const uint32_t in_dmc_finish = API0(&b, "fes_video_get_status");
    wb_end(&b);

    fes_console_t* console = console_new(false);
    console_load(console, &b);
    for (int frame = 0; frame < FRAMES; ++frame) {
        console_step(console, 1U);
        const int last = frame == 0 ? 0 : hits[frame - 1];
        CHECK_INT(peek(console, 0U), frame + 1); /* fes_on_dmc_finish() ran in this frame. */
        CHECK_INT(result(console, in_update), last);
        CHECK_INT(result(console, in_scanline), last);
        CHECK_INT(result(console, in_dmc_finish), last);
        static fes_debug_video_t v;
        CHECK(fes_debug_get_video(console, &v));
        CHECK_INT(v.status, hits[frame]);
    }
    fes_destroy(console);
}

static void test_validation(void) {
    wb_t b;
    wb_init(&b);
    wb_empty(&b, "fes_init");
    (void)wb_func(&b, "fes_update", "()");
    static const char bad_attributes[240] = {[239] = 4};
    wb_data(&b, 0U, bad_attributes, sizeof(bad_attributes));
    const uint32_t out_of_range[] = {
        API(&b, "fes_pal_set_backdrop", 64),        API(&b, "fes_pal_set_backdrop", -1),
        API(&b, "fes_pal_set_bg", 4, 0, 0, 0),      API(&b, "fes_pal_set_bg", 0, 0, 0, 64),
        API(&b, "fes_pal_set_obj", -1, 0, 0, 0),    API(&b, "fes_chr_set_bg_table", 2),
        API(&b, "fes_chr_set_obj_table", -1),       API(&b, "fes_bg_set_tile", 2, 0, 0, 0),
        API(&b, "fes_bg_set_tile", 0, 32, 0, 0),    API(&b, "fes_bg_set_tile", 0, 0, 30, 0),
        API(&b, "fes_bg_set_tile", 0, 0, 0, 256),   API(&b, "fes_bg_set_attr", 0, 16, 0, 0),
        API(&b, "fes_bg_set_attr", 0, 0, 15, 0),    API(&b, "fes_bg_set_attr", 0, 0, 0, 4),
        API(&b, "fes_bg_write_tiles", 2, 0, 960),   API(&b, "fes_bg_write_attrs", 0, 0, 240),
        API(&b, "fes_bg_clear", 0, 256, 0),         API(&b, "fes_bg_clear", 0, 0, 4),
        API(&b, "fes_spr_hide", 64),                API(&b, "fes_raster_watch_scanline", -2, 0),
    };
    const uint32_t invalid[] = {
        API(&b, "fes_video_set_mask", 16),        API(&b, "fes_bg_set_mirroring", 3),
        API(&b, "fes_bg_write_tiles", 0, 0, 959), API(&b, "fes_bg_write_attrs", 0, 0, 241),
    };
    wb_end(&b);
    fes_console_t* console = run(&b);
    for (size_t i = 0U; i < sizeof(out_of_range) / sizeof(out_of_range[0]); ++i) {
        CHECK_INT(result(console, out_of_range[i]), FES_ERR_OUT_OF_RANGE);
    }
    for (size_t i = 0U; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        CHECK_INT(result(console, invalid[i]), FES_ERR_INVALID_ARG);
    }
    CHECK(matches_reference(console)); /* Failed calls change nothing. */
    fes_destroy(console);
}

int main(void) {
    RUN(test_power_on);
    RUN(test_background);
    RUN(test_chr_banks);
    RUN(test_sprites);
    RUN(test_random_scenes);
    RUN(test_splits);
    RUN(test_raster_callbacks);
    RUN(test_partial_uploads);
    RUN(test_upload_limit);
    RUN(test_inspection);
    RUN(test_raster_inspection);
    RUN(test_status_in_callbacks);
    RUN(test_validation);
    return test_finish();
}
