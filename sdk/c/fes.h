/*
 * FES cartridge SDK: a single header for C11, no libc needed. C11 is the only officially supported
 * language; C++ is untested.
 *
 *     #include <fes.h>
 *
 *     FES_EXPORT(fes_init) void fes_init(void) { ... }
 *     FES_EXPORT(fes_update) void fes_update(void) { ... }
 *
 * Compilers may call memcpy(), memmove(), memset(), and memcmp() on their own. Define
 * FES_IMPLEMENT_MEM before including this header in exactly one source file to provide them.
 *
 * Building a cartridge, from the repository root, in the Nix devShell (it does not put the wasm32
 * clang on PATH, but passes it in $FES_WASM_CLANG, and the linker in $FES_WASM_LD):

"$FES_WASM_CLANG" --target=wasm32-unknown-unknown -std=c11 -O2 -ffreestanding \
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror -mbulk-memory -I sdk/c \
    -nostdlib "-fuse-ld=$FES_WASM_LD" \
    -Wl,--no-entry -Wl,--export-memory -Wl,-z,stack-size=16384 \
    -o hello.fes examples/carts/hello/hello.c

 * Without Nix, use a clang with the wasm32 target (with wasm-ld on PATH) in place of
 * "$FES_WASM_CLANG", and leave out -fuse-ld. With CMake, use fes_add_cart() of cmake/FesCart.cmake.
 * docs/cart-quickstart.md walks through all of it.
 *
 * Functions that return int32_t return FES_OK (0) or a negative FES_ERR_* code unless noted. A
 * pointer that leaves linear memory gives FES_ERR_FAULT, never a crash. The complete description is
 * docs/spec.md section 4.
 */
#ifndef FES_SDK_H
#define FES_SDK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- Attributes ---- */

#if defined(__wasm__)
#  define FES_IMPORT(name) __attribute__((import_module("fes"), import_name(#name)))
/* Exports a function to the console. Needed for fes_init, fes_update, and the callbacks. */
#  define FES_EXPORT(name) __attribute__((export_name(#name), used))
#else
/* Lets editors and static analyzers parse cartridges for other targets. */
#  define FES_IMPORT(name)
#  define FES_EXPORT(name)
#endif

/*
 * Embeds the metadata of docs/spec.md section 5.2. Use it once, at file scope, with a JSON string:
 *
 *     FES_CART_META("{\"schema\":1,\"id\":\"my-game\",\"title\":\"My Game\",\"save_bytes\":256}");
 */
#define FES_CART_META(json) FES_CART_META_(json)
#if defined(__wasm__)
/* C has no other way to create a custom section. The assembler shares C's string syntax. */
#  define FES_CART_META_(json)                                        \
      __asm__(".section .custom_section.fes.meta,\"\",@\n.ascii " #json \
              "\n.section .text,\"\",@\n")
#else
#  define FES_CART_META_(json) extern int fes_cart_meta_unused_
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Status codes ---- */

#define FES_OK 0
#define FES_ERR_INVALID_ARG (-1)   /* Wrong length, or unknown mode / flag. */
#define FES_ERR_OUT_OF_RANGE (-2)  /* Index, coordinate, or value outside its range. */
#define FES_ERR_FAULT (-3)         /* (ptr, len) is not inside linear memory. */
#define FES_ERR_LIMIT (-4)         /* A size or resource limit would be exceeded. */
#define FES_ERR_DENIED (-5)        /* The user or host refused the request. */
#define FES_ERR_BAD_CONTEXT (-6)   /* Not allowed inside this callback. */
#define FES_ERR_OUT_OF_MEMORY (-7)
#define FES_ERR_BAD_FORMAT (-8)    /* Malformed sound bank. */
#define FES_ERR_UNSUPPORTED (-9)   /* Unknown sound bank version, or missing callback export. */

/* ---- Hardware constants ---- */

#define FES_SCREEN_WIDTH 256
#define FES_SCREEN_HEIGHT 240
#define FES_NAMETABLE_COLS 32
#define FES_NAMETABLE_ROWS 30
#define FES_NAMETABLE_TILES 960
#define FES_ATTRIBUTE_COLS 16
#define FES_ATTRIBUTE_ROWS 15
#define FES_ATTRIBUTE_BLOCKS 240
#define FES_SPRITE_COUNT 64
#define FES_CHR_BANK_TILES 64
#define FES_CHR_BANK_BYTES 1024
#define FES_CHR_BANK_COUNT 256
#define FES_RASTER_SPLIT_COUNT 8
#define FES_DMC_MEMORY_BYTES 4096

/* ---- Functions the cartridge exports ---- */

void fes_init(void);   /* Once after power-on or reset. Required. */
void fes_update(void); /* 60 times per second. Required. */
/* Optional, and only called on request: by fes_raster_watch_scanline(), */
void fes_on_scanline(int32_t scanline);
/* fes_raster_watch_sprite0(), */
void fes_on_sprite0_hit(int32_t x, int32_t y);
/* and at the end of a sample played with FES_DMC_IRQ. Only audio functions work inside. */
void fes_on_dmc_finish(void);

/* ---- System and input ---- */

#define FES_BTN_A 0x01
#define FES_BTN_B 0x02
#define FES_BTN_SELECT 0x04
#define FES_BTN_START 0x08
#define FES_BTN_UP 0x10
#define FES_BTN_DOWN 0x20
#define FES_BTN_LEFT 0x40
#define FES_BTN_RIGHT 0x80

/* Frames completed since power-on: 0 during the first fes_update(). */
FES_IMPORT(fes_frame_count) int64_t fes_frame_count(void);
/* Return FES_BTN_* masks for player 0 or 1. */
FES_IMPORT(fes_btn_held) int32_t fes_btn_held(int32_t player);
FES_IMPORT(fes_btn_pressed) int32_t fes_btn_pressed(int32_t player);
FES_IMPORT(fes_btn_released) int32_t fes_btn_released(int32_t player);
/* Deterministic: the same seed (0 at power-on) always gives the same sequence. */
FES_IMPORT(fes_rand_u32) uint32_t fes_rand_u32(void);
FES_IMPORT(fes_rand_seed) void fes_rand_seed(uint32_t seed);
FES_IMPORT(fes_log) void fes_log(const char* utf8, int32_t len);

/* ---- Video: palettes, mask, status ---- */

#define FES_MASK_SHOW_BG 0x01
#define FES_MASK_SHOW_SPRITES 0x02
#define FES_MASK_CLIP_BG_LEFT 0x04
#define FES_MASK_CLIP_SPRITES_LEFT 0x08

#define FES_STATUS_SPRITE0_HIT 0x01
#define FES_STATUS_SPRITE_OVERFLOW 0x02

FES_IMPORT(fes_pal_set_backdrop) int32_t fes_pal_set_backdrop(int32_t color);
FES_IMPORT(fes_pal_set_bg) int32_t fes_pal_set_bg(int32_t pal, int32_t c1, int32_t c2, int32_t c3);
FES_IMPORT(fes_pal_set_obj)
int32_t fes_pal_set_obj(int32_t pal, int32_t c1, int32_t c2, int32_t c3);
/* FES_MASK_*. At power-on, backgrounds and sprites are shown without clipping. */
FES_IMPORT(fes_video_set_mask) int32_t fes_video_set_mask(int32_t flags);
/* Returns FES_STATUS_* of the previous frame. */
FES_IMPORT(fes_video_get_status) int32_t fes_video_get_status(void);

/* ---- Video: CHR banks ---- */

/*
 * Tiles live in banks of 64. Eight 1 KiB slots select the banks that are visible: slots 0-3 form
 * pattern table 0, slots 4-7 pattern table 1. At power-on, slot n shows bank n.
 *
 * Loads any whole number of tiles, starting at the first tile of `bank` and running on into the
 * following banks. 2bpp tiles take 16 bytes; indexed ones 64 bytes of values 0..3.
 */
FES_IMPORT(fes_chr_load_bank_2bpp)
int32_t fes_chr_load_bank_2bpp(int32_t bank, const void* data, int32_t len);
FES_IMPORT(fes_chr_load_bank_indexed)
int32_t fes_chr_load_bank_indexed(int32_t bank, const void* data, int32_t len);
/* `len` is 16 for a 2bpp tile or 64 for an indexed one. */
FES_IMPORT(fes_chr_set_tile)
int32_t fes_chr_set_tile(int32_t bank, int32_t tile_in_bank, const void* data, int32_t len);
FES_IMPORT(fes_chr_map_1k) int32_t fes_chr_map_1k(int32_t slot, int32_t bank);
FES_IMPORT(fes_chr_map_4k) int32_t fes_chr_map_4k(int32_t table, int32_t first_bank);
FES_IMPORT(fes_chr_set_bg_table) int32_t fes_chr_set_bg_table(int32_t table);
/* For 8x8 sprites. 8x16 sprites take the table from bit 0 of their tile number. */
FES_IMPORT(fes_chr_set_obj_table) int32_t fes_chr_set_obj_table(int32_t table);

/* ---- Video: background ---- */

#define FES_MIRROR_HORIZONTAL 0 /* Nametables on top of each other: for vertical scrolling. */
#define FES_MIRROR_VERTICAL 1   /* Side by side: for horizontal scrolling. */
#define FES_MIRROR_SINGLE 2

FES_IMPORT(fes_bg_set_mirroring) int32_t fes_bg_set_mirroring(int32_t mode);
/* Any values; they wrap at 512 and 480. */
FES_IMPORT(fes_bg_set_scroll) int32_t fes_bg_set_scroll(int32_t x, int32_t y);
FES_IMPORT(fes_bg_set_tile)
int32_t fes_bg_set_tile(int32_t nametable, int32_t tx, int32_t ty, int32_t tile);
/* Palette of one 16x16 pixel block. */
FES_IMPORT(fes_bg_set_attr)
int32_t fes_bg_set_attr(int32_t nametable, int32_t bx, int32_t by, int32_t pal);
/* Whole nametable: `count` must be FES_NAMETABLE_TILES or FES_ATTRIBUTE_BLOCKS. */
FES_IMPORT(fes_bg_write_tiles)
int32_t fes_bg_write_tiles(int32_t nametable, const uint8_t* tiles, int32_t count);
FES_IMPORT(fes_bg_write_attrs)
int32_t fes_bg_write_attrs(int32_t nametable, const uint8_t* palettes, int32_t count);
FES_IMPORT(fes_bg_clear) int32_t fes_bg_clear(int32_t nametable, int32_t tile, int32_t pal);

/* ---- Video: sprites ---- */

#define FES_SPR_MODE_8X8 0
#define FES_SPR_MODE_8X16 1

#define FES_SPR_BEHIND_BG 0x01
#define FES_SPR_FLIP_H 0x02
#define FES_SPR_FLIP_V 0x04

FES_IMPORT(fes_spr_set_mode) int32_t fes_spr_set_mode(int32_t mode);
/* (x, y) is the top left corner on the screen. Negative values are errors: see fes_spr_draw(). */
FES_IMPORT(fes_spr_set)
int32_t fes_spr_set(int32_t index, int32_t x, int32_t y, int32_t tile, int32_t pal, int32_t flags);
FES_IMPORT(fes_spr_hide) int32_t fes_spr_hide(int32_t index);
FES_IMPORT(fes_spr_clear_all) int32_t fes_spr_clear_all(void);

/* ---- Video: raster effects ---- */

/*
 * Inside fes_on_scanline() and fes_on_sprite0_hit(), only fes_bg_set_scroll(), fes_pal_*(),
 * fes_chr_set_*(), fes_chr_map_*(), and fes_video_set_mask() work, besides functions without side
 * effects, fes_log(), and fes_rand_*(). What they set stays set, so restore it in fes_update().
 */
FES_IMPORT(fes_raster_clear) void fes_raster_clear(void);
/* Scrolls differently from `scanline` to the end of each frame. Scanline -1 disables the slot. */
FES_IMPORT(fes_raster_set_split)
int32_t fes_raster_set_split(int32_t slot, int32_t scanline, int32_t scroll_x, int32_t scroll_y);
/* Calls fes_on_scanline() before drawing the line. Scanline -1 stands for all of them. */
FES_IMPORT(fes_raster_watch_scanline)
int32_t fes_raster_watch_scanline(int32_t scanline, int32_t enable);
/* Calls fes_on_sprite0_hit() after the line with the hit. */
FES_IMPORT(fes_raster_watch_sprite0) int32_t fes_raster_watch_sprite0(int32_t enable);

/* ---- Audio: sound driver ---- */

/* Banks in the FES Audio Format (docs/spec.md section 4.7) are copied. */
FES_IMPORT(fes_sfx_load_bank) int32_t fes_sfx_load_bank(const void* bank, int32_t len);
/* Higher priorities (0..255) win a channel. Playing a sound that is still active restarts it. */
FES_IMPORT(fes_sfx_play) int32_t fes_sfx_play(int32_t sfx, int32_t priority);
/* -1 stops all. */
FES_IMPORT(fes_sfx_stop) int32_t fes_sfx_stop(int32_t sfx);
FES_IMPORT(fes_bgm_load) int32_t fes_bgm_load(const void* bank, int32_t len);
FES_IMPORT(fes_bgm_play) int32_t fes_bgm_play(int32_t song, int32_t loop);
FES_IMPORT(fes_bgm_stop) int32_t fes_bgm_stop(void);
FES_IMPORT(fes_bgm_pause) int32_t fes_bgm_pause(int32_t paused);

/* ---- Audio: 2A03 channels ---- */

/*
 * These take a channel away from the sound driver until fes_apu_release() or until a new sound that
 * uses the channel is played.
 */

#define FES_APU_PULSE1 0
#define FES_APU_PULSE2 1
#define FES_APU_TRIANGLE 2
#define FES_APU_NOISE 3
#define FES_APU_DMC 4

#define FES_DUTY_12_5 0
#define FES_DUTY_25 1
#define FES_DUTY_50 2
#define FES_DUTY_75 3

/* `vol_env`: a constant volume, or a decay from 15 that takes a step every period + 1 ticks. */
#define FES_ENV_VOLUME(volume) (((volume) & 0x0F) | 0x10)
#define FES_ENV_DECAY(period) (((period) & 0x0F) | FES_ENV_RESTART)
#define FES_ENV_LOOP 0x20
#define FES_ENV_RESTART 0x40

/* `sweep`: 0, or bend the pitch every period + 1 half frames, upwards if `up`. */
#define FES_SWEEP_NONE 0
#define FES_SWEEP(period, up, shift) \
    (0x180 | (((period) & 7) << 4) | ((up) ? 0x08 : 0) | ((shift) & 7))

/* `len_flags`: FES_LEN_HOLD plays until told otherwise, FES_LEN_OFF silences the channel. */
#define FES_LEN_HOLD 0
#define FES_LEN(half_frames) (((half_frames) & 0xFF) | 0x300) /* Stops after n / 120 seconds. */
#define FES_LEN_RESET_PHASE 0x400                             /* Pulse only; can be added. */
#define FES_LEN_OFF 0x800

/* `linear`: the triangle's own, finer length counter. */
#define FES_LINEAR_HOLD 0
#define FES_LINEAR(quarter_frames) (((quarter_frames) & 0x7F) | 0x300) /* n / 240 seconds. */
#define FES_LINEAR_CONTROL 0x80

#define FES_DMC_LOOP 0x01
#define FES_DMC_IRQ 0x02 /* Call fes_on_dmc_finish() at the end. */

FES_IMPORT(fes_apu_pulse)
int32_t fes_apu_pulse(
    int32_t channel, /* 0 or 1 */
    int32_t period,  /* 0..2047 */
    int32_t duty,
    int32_t vol_env,
    int32_t sweep,
    int32_t len_flags
);
FES_IMPORT(fes_apu_triangle)
int32_t fes_apu_triangle(int32_t period, int32_t linear, int32_t len_flags);
/* `period` is 1..65535. */
FES_IMPORT(fes_apu_noise)
int32_t fes_apu_noise(int32_t period, int32_t short_mode, int32_t vol_env, int32_t len_flags);
FES_IMPORT(fes_apu_dmc_write)
int32_t fes_apu_dmc_write(int32_t offset, const void* data, int32_t len);
FES_IMPORT(fes_apu_dmc_play)
int32_t fes_apu_dmc_play(int32_t period, int32_t offset, int32_t len, int32_t flags);
/* Claims the DMC channel, like fes_apu_dmc_play(). Use fes_apu_release() to give it back. */
FES_IMPORT(fes_apu_dmc_stop) int32_t fes_apu_dmc_stop(void);
/* Sets the 7-bit DAC directly. Does not claim the channel. */
FES_IMPORT(fes_apu_dmc_level) int32_t fes_apu_dmc_level(int32_t level);
/* Returns 1 while a sample plays, else 0. */
FES_IMPORT(fes_apu_dmc_active) int32_t fes_apu_dmc_active(void);
/* Gives a channel (FES_APU_*, or -1 for all) back to the sound driver at the end of the frame. */
FES_IMPORT(fes_apu_release) int32_t fes_apu_release(int32_t channel);

#define FES_NOTE_PULSE 0
#define FES_NOTE_TRIANGLE 1
#define FES_NOTE_NOISE 2 /* The low 4 bits of the note select an NES noise period. */
#define FES_NOTE_DMC 3   /* The low 4 bits of the note select an NES sample rate. */

/* Returns the timer period of MIDI note 0..127 (69 is A4, 440 Hz). */
FES_IMPORT(fes_apu_note_to_period)
int32_t fes_apu_note_to_period(int32_t type, int32_t midi_note);

/* ---- Save data ---- */

FES_IMPORT(fes_save_get_size) int32_t fes_save_get_size(void);
/* Returns the number of bytes read, which is less than `len` at the end of the save data. */
FES_IMPORT(fes_save_read) int32_t fes_save_read(int32_t offset, void* out, int32_t len);
/* Grows the save data as needed. More than 64 KiB needs the user's permission. */
FES_IMPORT(fes_save_write) int32_t fes_save_write(int32_t offset, const void* data, int32_t len);
/* Asks the host to write the save data to disk soon. */
FES_IMPORT(fes_save_commit) int32_t fes_save_commit(void);

/* ---- Helpers ---- */

/* Whether any of `buttons` is down / went down in this frame. False if `player` is invalid. */
static inline bool fes_held(int32_t player, int32_t buttons) {
    const int32_t held = fes_btn_held(player);
    return held >= 0 && (held & buttons) != 0;
}

static inline bool fes_pressed(int32_t player, int32_t buttons) {
    const int32_t pressed = fes_btn_pressed(player);
    return pressed >= 0 && (pressed & buttons) != 0;
}

/* Returns 0..limit-1. */
static inline uint32_t fes_rand_below(uint32_t limit) {
    return (uint32_t)(((uint64_t)fes_rand_u32() * limit) >> 32);
}

static inline void fes_log_str(const char* text) {
    int32_t len = 0;
    while (len < INT32_MAX && text[len] != '\0') {
        ++len;
    }
    fes_log(text, len);
}

/*
 * Like fes_spr_set(), but hides sprites whose corner is off the screen, so any position is valid.
 * A sprite therefore disappears as soon as it touches the left or top edge. With
 * FES_MASK_CLIP_SPRITES_LEFT, the visible area starts at x = 8, so sprites can slide in smoothly
 * from the left. The top edge has no such trick, as on the NES.
 */
static inline int32_t fes_spr_draw(
    int32_t index,
    int32_t x,
    int32_t y,
    int32_t tile,
    int32_t pal,
    int32_t flags
) {
    if (x < 0 || x >= FES_SCREEN_WIDTH || y < 0 || y >= FES_SCREEN_HEIGHT) {
        return fes_spr_hide(index);
    }
    return fes_spr_set(index, x, y, tile, pal, flags);
}

/*
 * Rectangles of a nametable, built on fes_bg_set_tile() and fes_bg_set_attr().
 *
 * All arguments, and all the values to be written, are checked before the first
 * write, so a call that they make fail changes nothing. An error of the console
 * (FES_ERR_BAD_CONTEXT in a raster callback) is returned as soon as it occurs.
 * A rectangle must lie inside its nametable; it never wraps into another one.
 * An empty one (w == 0 or h == 0) is allowed anywhere up to the far edges and
 * writes nothing.
 *
 * Source rows are `stride` bytes apart. `stride` must be at least `w`, even for
 * a single row or an empty rectangle (FES_ERR_INVALID_ARG); 0 is not a
 * shorthand. The source may be NULL only if the rectangle is empty, and
 * otherwise must lie inside linear memory (FES_ERR_FAULT).
 */

/* Checks a rectangle against a `cols` x `rows` area of nametable `nt`. */
static inline int32_t fes_rect_check_(
    int32_t nt, int32_t x, int32_t y, int32_t w, int32_t h, int32_t cols, int32_t rows
) {
    if (nt < 0 || nt > 1) {
        return FES_ERR_OUT_OF_RANGE;
    }
    if (w < 0 || h < 0) {
        return FES_ERR_INVALID_ARG;
    }
    /* Subtractions: x + w could overflow. */
    if (x < 0 || y < 0 || x > cols || y > rows || w > cols - x || h > rows - y) {
        return FES_ERR_OUT_OF_RANGE;
    }
    return FES_OK;
}

/* Checks the source of a non-empty rectangle, with 0 < w <= stride and h > 0. */
static inline int32_t
fes_rect_check_source_(const uint8_t* source, int32_t w, int32_t h, int32_t stride) {
    if (source == NULL) {
        return FES_ERR_FAULT;
    }
    /* The source spans (h - 1) * stride + w bytes, which must not overflow. */
    if (h > 1 && stride > (INT32_MAX - w) / (h - 1)) {
        return FES_ERR_OUT_OF_RANGE;
    }
#if defined(__wasm__)
    /* Reading past the end of memory would trap, possibly after some writes. */
    const uint64_t end = (uint64_t)(uintptr_t)source + (uint64_t)((h - 1) * stride + w);
    if (end > (uint64_t)__builtin_wasm_memory_size(0) * 65536U) {
        return FES_ERR_FAULT;
    }
#endif
    return FES_OK;
}

/* Copies w x h tiles to (tx, ty). */
static inline int32_t fes_bg_write_tile_rect(
    int32_t nt, int32_t tx, int32_t ty, int32_t w, int32_t h, const uint8_t* tiles, int32_t stride
) {
    int32_t status = fes_rect_check_(nt, tx, ty, w, h, FES_NAMETABLE_COLS, FES_NAMETABLE_ROWS);
    if (status != FES_OK) {
        return status;
    }
    if (stride < w) {
        return FES_ERR_INVALID_ARG;
    }
    if (w == 0 || h == 0) {
        return FES_OK;
    }
    status = fes_rect_check_source_(tiles, w, h, stride);
    if (status != FES_OK) {
        return status;
    }
    for (int32_t row = 0; row < h; ++row) {
        for (int32_t col = 0; col < w; ++col) {
            status = fes_bg_set_tile(nt, tx + col, ty + row, tiles[row * stride + col]);
            if (status != FES_OK) {
                return status;
            }
        }
    }
    return FES_OK;
}

/* Fills w x h tiles at (tx, ty) with one tile. */
static inline int32_t
fes_bg_fill_tile_rect(int32_t nt, int32_t tx, int32_t ty, int32_t w, int32_t h, uint8_t tile) {
    int32_t status = fes_rect_check_(nt, tx, ty, w, h, FES_NAMETABLE_COLS, FES_NAMETABLE_ROWS);
    if (status != FES_OK) {
        return status;
    }
    for (int32_t row = 0; row < h; ++row) {
        for (int32_t col = 0; col < w; ++col) {
            status = fes_bg_set_tile(nt, tx + col, ty + row, tile);
            if (status != FES_OK) {
                return status;
            }
        }
    }
    return FES_OK;
}

/*
 * Copies w x h palettes (0..3) to the 16x16 pixel blocks at (bx, by). If any of
 * them is greater than 3, returns FES_ERR_OUT_OF_RANGE. The bytes that `stride`
 * skips are not looked at.
 */
static inline int32_t fes_bg_write_attr_rect(
    int32_t nt, int32_t bx, int32_t by, int32_t w, int32_t h, const uint8_t* attrs, int32_t stride
) {
    int32_t status = fes_rect_check_(nt, bx, by, w, h, FES_ATTRIBUTE_COLS, FES_ATTRIBUTE_ROWS);
    if (status != FES_OK) {
        return status;
    }
    if (stride < w) {
        return FES_ERR_INVALID_ARG;
    }
    if (w == 0 || h == 0) {
        return FES_OK;
    }
    status = fes_rect_check_source_(attrs, w, h, stride);
    if (status != FES_OK) {
        return status;
    }
    for (int32_t row = 0; row < h; ++row) {
        for (int32_t col = 0; col < w; ++col) {
            if (attrs[row * stride + col] > 3) {
                return FES_ERR_OUT_OF_RANGE;
            }
        }
    }
    for (int32_t row = 0; row < h; ++row) {
        for (int32_t col = 0; col < w; ++col) {
            status = fes_bg_set_attr(nt, bx + col, by + row, attrs[row * stride + col]);
            if (status != FES_OK) {
                return status;
            }
        }
    }
    return FES_OK;
}

/* Plays a MIDI note on pulse channel 0 or 1 until the channel is changed or released. */
static inline int32_t fes_pulse_note(int32_t channel, int32_t note, int32_t duty, int32_t volume) {
    const int32_t period = fes_apu_note_to_period(FES_NOTE_PULSE, note);
    if (period < 0) {
        return period;
    }
    return fes_apu_pulse(
        channel, period, duty, FES_ENV_VOLUME(volume), FES_SWEEP_NONE, FES_LEN_HOLD
    );
}

#ifdef __cplusplus
}
#endif

/*
 * Compilers may call memcpy(), memmove(), memset(), and memcmp() even in freestanding code. Without
 * a libc, define FES_IMPLEMENT_MEM before including this header in exactly one source file.
 */
#if defined(FES_IMPLEMENT_MEM) && defined(__wasm__)
#  ifdef __cplusplus
extern "C" {
#  endif
void* memcpy(void* out, const void* in, size_t size);
void* memmove(void* out, const void* in, size_t size);
void* memset(void* out, int value, size_t size);
int memcmp(const void* a, const void* b, size_t size);

/* Keeps the compiler from turning these loops back into calls of the functions themselves. */
__attribute__((no_builtin)) void* memmove(void* out, const void* in, size_t size) {
    unsigned char* to = (unsigned char*)out;
    const unsigned char* from = (const unsigned char*)in;
    if ((uintptr_t)to < (uintptr_t)from) {
        for (size_t i = 0; i < size; ++i) {
            to[i] = from[i];
        }
    } else {
        for (size_t i = size; i > 0; --i) {
            to[i - 1] = from[i - 1];
        }
    }
    return out;
}

__attribute__((no_builtin)) void* memcpy(void* out, const void* in, size_t size) {
    return memmove(out, in, size);
}

__attribute__((no_builtin)) void* memset(void* out, int value, size_t size) {
    unsigned char* to = (unsigned char*)out;
    for (size_t i = 0; i < size; ++i) {
        to[i] = (unsigned char)value;
    }
    return out;
}

__attribute__((no_builtin)) int memcmp(const void* a, const void* b, size_t size) {
    const unsigned char* x = (const unsigned char*)a;
    const unsigned char* y = (const unsigned char*)b;
    for (size_t i = 0; i < size; ++i) {
        if (x[i] != y[i]) {
            return x[i] < y[i] ? -1 : 1;
        }
    }
    return 0;
}
#  ifdef __cplusplus
}
#  endif
#endif /* FES_IMPLEMENT_MEM */

#endif /* FES_SDK_H */
