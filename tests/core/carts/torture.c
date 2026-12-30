/*
 * Uses as much of the console as possible in every frame, from constructors to growing memory. The
 * determinism tests compare its output across save states and consoles.
 */

#define FES_IMPLEMENT_MEM
#include <fes.h>

FES_CART_META("{\"schema\":1,\"id\":\"fes.test.torture\",\"title\":\"Torture\",\"save_bytes\":64}");

#define ARRAY_SIZE(array) (int32_t)(sizeof(array) / sizeof((array)[0]))

/* Song 0: pulse 1 and triangle. Effect 0: pulse 1 and noise. */
static const uint8_t bgm[] = {
    'F', 'B', 'G', 'M', 1, 0, 1, 0, 12, 0, 0, 0,
    0x05, 0, 0, 0, 24, 0, 0, 0, 33, 0, 0, 0,
    0x82, 7, 0x84, 1, 60, 64, 67, 0x81, 0x80,
    0x82, 14, 48, 43, 0x80,
};
static const uint8_t sfx[] = {
    'F', 'S', 'F', 'X', 1, 0, 1, 0, 12, 0, 0, 0,
    0x09, 0, 0, 0, 24, 0, 0, 0, 34, 0, 0, 0,
    0x83, 0x03, 0x85, 0x9B, 0x82, 6, 84, 88, 0x80, 0,
    0x82, 9, 0x13, 0x80,
};

typedef struct actor {
    int32_t x, y, dx, dy;
} actor_t;

static actor_t actors[FES_SPRITE_COUNT]; /* .bss */
static int32_t scroll = 3;               /* .data */
static uint32_t lines;
static uint32_t hits;
static uint32_t samples;
static int32_t constructed;
/* Volatile: the calls must go through the table. */
static void (*volatile behavior)(actor_t* a);

static void bounce(actor_t* a) {
    a->x += a->dx;
    a->y += a->dy;
    if (a->x < -8 || a->x > 260) {
        a->dx = -a->dx;
    }
    if (a->y < -8 || a->y > 245) {
        a->dy = -a->dy;
    }
}

static void drift(actor_t* a) {
    a->x = (a->x + 1) & 0xFF;
    a->y += (int32_t)(fes_rand_u32() & 1U);
    a->y %= 240;
}

__attribute__((constructor)) static void construct(void) {
    constructed = 7;
}

FES_EXPORT(fes_init) void fes_init(void) {
    uint8_t tiles[FES_CHR_BANK_BYTES];
    uint8_t map[FES_NAMETABLE_TILES];
    uint8_t attributes[FES_ATTRIBUTE_BLOCKS];
    for (int32_t bank = 0; bank < 16; ++bank) {
        for (int32_t i = 0; i < ARRAY_SIZE(tiles); ++i) {
            tiles[i] = (uint8_t)(fes_rand_u32() & (i % 16 < 8 ? 0x7EU : 0x3CU));
        }
        fes_chr_load_bank_2bpp(bank, tiles, sizeof(tiles));
    }
    for (int32_t nametable = 0; nametable < 2; ++nametable) {
        for (int32_t i = 0; i < ARRAY_SIZE(map); ++i) {
            map[i] = (uint8_t)fes_rand_below(256);
        }
        for (int32_t i = 0; i < ARRAY_SIZE(attributes); ++i) {
            attributes[i] = (uint8_t)fes_rand_below(4);
        }
        fes_bg_write_tiles(nametable, map, sizeof(map));
        fes_bg_write_attrs(nametable, attributes, sizeof(attributes));
    }
    for (int32_t pal = 0; pal < 4; ++pal) {
        fes_pal_set_bg(pal, 0x11 + pal, 0x21 + pal, 0x31 + pal);
        fes_pal_set_obj(pal, 0x16 + pal, 0x26 + pal, 0x36 + pal);
    }
    for (int32_t i = 0; i < ARRAY_SIZE(actors); ++i) {
        const actor_t actor = {
            (int32_t)fes_rand_below(256),
            (int32_t)fes_rand_below(240),
            1 + (int32_t)fes_rand_below(3),
            1 + (int32_t)fes_rand_below(3),
        };
        actors[i] = actor;
    }
    fes_bg_set_mirroring(FES_MIRROR_VERTICAL);
    fes_raster_watch_scanline(120, 1);
    fes_raster_watch_scanline(180, 1);
    fes_raster_watch_sprite0(1);
    for (int32_t i = 0; i < FES_DMC_MEMORY_BYTES; i += ARRAY_SIZE(tiles)) {
        fes_apu_dmc_write(i, tiles, sizeof(tiles));
    }
    fes_sfx_load_bank(sfx, sizeof(sfx));
    fes_bgm_load(bgm, sizeof(bgm));
    fes_bgm_play(0, 1);
    behavior = bounce;
    fes_log_str(constructed == 7 ? "ready" : "constructors did not run");
}

FES_EXPORT(fes_update) void fes_update(void) {
    const int32_t frame = (int32_t)fes_frame_count();

    scroll += fes_held(0, FES_BTN_RIGHT) ? 3 : 1;
    fes_bg_set_scroll(scroll, scroll / 2);
    fes_chr_map_1k(1, 4 + (frame / 8) % 4);
    fes_raster_set_split(0, 32 + frame % 64, -scroll, frame);
    fes_pal_set_backdrop((frame / 16) % 64);

    if (fes_pressed(0, FES_BTN_SELECT) || frame % 50 == 49) {
        behavior = behavior == bounce ? drift : bounce;
        fes_spr_set_mode((frame / 50) % 2);
    }
    for (int32_t i = 0; i < ARRAY_SIZE(actors); ++i) {
        actor_t* a = &actors[i];
        behavior(a);
        fes_spr_draw(i, a->x, a->y, (i * 5 + frame / 4) & 0xFF, i & 3, (i >> 2) & 7);
    }

    if (fes_pressed(0, FES_BTN_A) || frame % 23 == 0) {
        fes_sfx_play(0, 1);
    }
    if (frame % 40 == 0) {
        fes_apu_dmc_play(fes_apu_note_to_period(FES_NOTE_DMC, 12), 64, 600, FES_DMC_IRQ);
    }
    if (frame % 64 == 10) {
        fes_pulse_note(1, 60 + (frame / 64) % 12, FES_DUTY_25, 9);
    } else if (frame % 64 == 40) {
        fes_apu_release(FES_APU_PULSE2);
    }

    /* A page every 30 frames until the limit; the end of the new page is used at once. */
    if (frame % 30 == 29 && __builtin_wasm_memory_grow(0, 1) != (size_t)-1) {
        uint8_t* end = (uint8_t*)(__builtin_wasm_memory_size(0) * 65536U);
        memset(end - 256, frame & 0xFF, 256);
    }
    const int32_t record[4] = {
        frame, (int32_t)lines, (int32_t)hits,
        (int32_t)(samples + *(uint8_t*)(__builtin_wasm_memory_size(0) * 65536U - 1U)),
    };
    fes_save_write((frame % 4) * 16, record, sizeof(record));
    fes_pal_set_bg(3, record[1] & 63, record[2] & 63, record[3] & 63);
}

FES_EXPORT(fes_on_scanline) void fes_on_scanline(int32_t scanline) {
    ++lines;
    fes_pal_set_backdrop((scanline + (int32_t)lines) & 63);
    fes_chr_map_1k(2, scanline == 120 ? 9 : 2);
}

FES_EXPORT(fes_on_sprite0_hit) void fes_on_sprite0_hit(int32_t x, int32_t y) {
    hits += (uint32_t)(x + y);
}

FES_EXPORT(fes_on_dmc_finish) void fes_on_dmc_finish(void) {
    if (++samples % 3U != 0U) {
        fes_apu_dmc_play(200, 0, 100, FES_DMC_IRQ);
    }
}
