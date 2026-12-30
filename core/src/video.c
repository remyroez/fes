#include "internal.h"

#include <stdlib.h>

#define FES_MASK_ALL                                                                 \
    (FES_VIDEO_SHOW_BG | FES_VIDEO_SHOW_SPRITES | FES_VIDEO_CLIP_BG_LEFT |           \
     FES_VIDEO_CLIP_SPRITES_LEFT)
#define FES_SPRITE_FLAGS_ALL (FES_SPRITE_BEHIND_BG | FES_SPRITE_FLIP_H | FES_SPRITE_FLIP_V)
#define FES_SLOTS_PER_TABLE (FES_CHR_SLOT_COUNT / FES_PATTERN_TABLE_COUNT)
#define FES_SCROLL_WIDTH (2 * (int32_t)FES_SCREEN_WIDTH)
#define FES_SCROLL_HEIGHT (2 * (int32_t)FES_SCREEN_HEIGHT)

/* Whether 0 <= value < limit. */
static bool fes_below(int32_t value, uint32_t limit) {
    return value >= 0 && (uint32_t)value < limit;
}

/* ---- MOJO-8 synchronization ---- */

static fes_status_t fes_push_tile(fes_console_t* console, uint32_t slot, uint32_t tile) {
    const fes_video_t* v = &console->video;
    const size_t index = (size_t)v->regs.chr_slots[slot] * FES_CHR_BANK_TILES + tile;
    uint8_t pixels[FES_TILE_PIXELS];
    fes_chr_unpack_tile(v->chr + index * FES_TILE_BYTES, pixels);
    return fes_status_from_mojo8(mojo8_video_set_pattern_tile(
        console->mojo,
        (uint8_t)(slot / FES_SLOTS_PER_TABLE),
        (uint16_t)((slot % FES_SLOTS_PER_TABLE) * FES_CHR_BANK_TILES + tile),
        pixels,
        sizeof(pixels)
    ));
}

static fes_status_t fes_push_slot(fes_console_t* console, uint32_t slot) {
    fes_console_charge(console, FES_CHR_BANK_TILES * FES_TILE_PIXELS);
    fes_status_t status = FES_OK;
    for (uint32_t tile = 0U; tile < FES_CHR_BANK_TILES && status == FES_OK; ++tile) {
        status = fes_push_tile(console, slot, tile);
    }
    return status;
}

static fes_status_t fes_push_mask(fes_console_t* console) {
    const uint8_t flags = console->video.regs.mask;
    const mojo8_video_mask_t mask = {
        .show_bg = (flags & FES_VIDEO_SHOW_BG) != 0U,
        .show_sprites = (flags & FES_VIDEO_SHOW_SPRITES) != 0U,
        .clip_bg_left = (flags & FES_VIDEO_CLIP_BG_LEFT) != 0U,
        .clip_sprites_left = (flags & FES_VIDEO_CLIP_SPRITES_LEFT) != 0U,
    };
    return fes_status_from_mojo8(mojo8_video_set_mask(console->mojo, &mask));
}

static fes_status_t fes_push_scroll(fes_console_t* console, uint16_t x, uint16_t y) {
    return fes_status_from_mojo8(mojo8_video_set_bg_scroll(console->mojo, x, y));
}

static fes_status_t fes_push_sprite(fes_console_t* console, uint32_t index) {
    const fes_debug_sprite_t* s = &console->video.regs.sprites[index];
    const mojo8_sprite_t sprite = {
        .x = s->x,
        .y = s->y,
        .tile_index = s->tile,
        .palette = s->palette,
        .flags = s->flags, /* FES_SPRITE_* and MOJO8_SPRITE_FLAG_* have the same values. */
    };
    return fes_status_from_mojo8(mojo8_video_set_sprite(console->mojo, (uint16_t)index, &sprite));
}

static fes_status_t fes_push_nametable_tiles(fes_console_t* console, uint32_t nametable) {
    uint16_t tiles[FES_NAMETABLE_TILES];
    for (size_t i = 0U; i < FES_NAMETABLE_TILES; ++i) {
        tiles[i] = console->video.regs.tiles[nametable][i];
    }
    return fes_status_from_mojo8(mojo8_video_write_nametable_tiles(
        console->mojo, (uint8_t)nametable, tiles, FES_NAMETABLE_TILES
    ));
}

static fes_status_t fes_push_nametable_attributes(fes_console_t* console, uint32_t nametable) {
    return fes_status_from_mojo8(mojo8_video_write_nametable_blocks(
        console->mojo,
        (uint8_t)nametable,
        console->video.regs.attributes[nametable],
        FES_ATTRIBUTE_BLOCKS
    ));
}

static fes_status_t fes_push_palette(fes_console_t* console, bool obj, uint32_t palette) {
    const fes_video_regs_t* r = &console->video.regs;
    return fes_status_from_mojo8(
        obj ? mojo8_video_set_obj_palette(
                  console->mojo, (uint8_t)palette, r->obj_palettes[palette], FES_SUBPALETTE_COLORS
              )
            : mojo8_video_set_bg_palette(
                  console->mojo, (uint8_t)palette, r->bg_palettes[palette], FES_SUBPALETTE_COLORS
              )
    );
}

/* Writes the whole of `regs` to MOJO-8. Every value has been validated, so nothing here fails. */
static fes_status_t fes_push_all(fes_console_t* console) {
    const fes_video_regs_t* r = &console->video.regs;
    mojo8_context_t* mojo = console->mojo;
    fes_status_t result = FES_OK;
#define FES_PUSH(call)                             \
    do {                                           \
        const fes_status_t push_status = (call);   \
        result = result == FES_OK ? push_status : result; \
    } while (0)
    FES_PUSH(fes_status_from_mojo8(mojo8_video_set_backdrop_color(mojo, r->backdrop)));
    for (uint32_t i = 0U; i < FES_SUBPALETTE_COUNT; ++i) {
        FES_PUSH(fes_push_palette(console, false, i));
        FES_PUSH(fes_push_palette(console, true, i));
    }
    FES_PUSH(fes_push_mask(console));
    FES_PUSH(fes_status_from_mojo8(
        mojo8_video_set_mirroring(mojo, (mojo8_mirroring_t)r->mirroring)
    ));
    FES_PUSH(fes_status_from_mojo8(mojo8_video_set_bg_pattern_table(mojo, r->bg_table)));
    FES_PUSH(fes_status_from_mojo8(mojo8_video_set_obj_pattern_table(mojo, r->obj_table)));
    FES_PUSH(fes_status_from_mojo8(
        mojo8_video_set_sprite_mode(mojo, (mojo8_sprite_mode_t)r->sprite_mode)
    ));
    FES_PUSH(fes_status_from_mojo8(mojo8_video_set_sprite_offset(mojo, 0, 0)));
    FES_PUSH(fes_push_scroll(console, r->scroll_x, r->scroll_y));
    for (uint32_t i = 0U; i < FES_NAMETABLE_COUNT; ++i) {
        FES_PUSH(fes_push_nametable_tiles(console, i));
        FES_PUSH(fes_push_nametable_attributes(console, i));
    }
    for (uint32_t i = 0U; i < FES_SPRITE_COUNT; ++i) {
        FES_PUSH(fes_push_sprite(console, i));
    }
    for (uint32_t i = 0U; i < FES_CHR_SLOT_COUNT; ++i) {
        FES_PUSH(fes_push_slot(console, i));
    }
#undef FES_PUSH
    return result;
}

/* ---- Life cycle ---- */

bool fes_video_init(fes_console_t* console) {
    fes_video_t* v = &console->video;
    v->chr = (uint8_t*)calloc(FES_CHR_BANK_COUNT, FES_CHR_BANK_BYTES);
    v->chr_bank_count = v->chr == NULL ? 0U : FES_CHR_BANK_COUNT;
    return v->chr != NULL;
}

void fes_video_free(fes_console_t* console) {
    free(console->video.chr);
    console->video.chr = NULL;
    console->video.chr_bank_count = 0U;
}

fes_status_t fes_video_reset(fes_console_t* console) {
    fes_video_t* v = &console->video;
    fes_video_regs_t* r = &v->regs;
    memset(r, 0, sizeof(*r));
    r->mask = FES_VIDEO_SHOW_BG | FES_VIDEO_SHOW_SPRITES;
    for (uint32_t i = 0U; i < FES_CHR_SLOT_COUNT; ++i) {
        r->chr_slots[i] = i;
    }
    for (uint32_t i = 0U; i < FES_SPRITE_COUNT; ++i) {
        r->sprites[i].y = FES_SPRITE_HIDDEN_Y;
    }
    /* Only developer mode grows the pool; give the memory back if that is possible. */
    if (v->chr_bank_count > FES_CHR_BANK_COUNT) {
        uint8_t* chr =
            (uint8_t*)realloc(v->chr, (size_t)FES_CHR_BANK_COUNT * FES_CHR_BANK_BYTES);
        v->chr = chr != NULL ? chr : v->chr;
        v->chr_bank_count = FES_CHR_BANK_COUNT;
    }
    memset(v->chr, 0, (size_t)v->chr_bank_count * FES_CHR_BANK_BYTES);
    return fes_push_all(console);
}

/* ---- Rendering and raster effects ---- */

fes_status_t fes_video_render(fes_console_t* console) {
    fes_video_regs_t* r = &console->video.regs;
    fes_status_t status = fes_status_from_mojo8(
        mojo8_video_render(console->mojo, console->framebuffer, FES_SCREEN_WIDTH)
    );
    mojo8_video_status_t latched = {false, false};
    if (status == FES_OK) {
        status = fes_status_from_mojo8(mojo8_video_get_status(console->mojo, &latched));
    }
    r->status = (uint8_t)((latched.sprite_0_hit ? FES_VIDEO_STATUS_SPRITE0_HIT : 0U) |
                          (latched.sprite_overflow ? FES_VIDEO_STATUS_SPRITE_OVERFLOW : 0U));
    /* Splits only last until the end of the frame. */
    return status == FES_OK ? fes_push_scroll(console, r->scroll_x, r->scroll_y) : status;
}

void fes_video_on_scanline(mojo8_context_t* ctx, uint16_t scanline, void* user_data) {
    (void)ctx;
    fes_console_t* console = (fes_console_t*)user_data;
    const fes_video_regs_t* r = &console->video.regs;
    for (uint32_t i = 0U; i < FES_RASTER_SPLIT_COUNT; ++i) {
        const fes_debug_split_t* split = &r->splits[i];
        if (split->active && split->scanline == scanline) {
            (void)fes_push_scroll(console, split->scroll_x, split->scroll_y);
        }
    }
    if ((r->watched_lines[scanline / 8U] & (1U << (scanline % 8U))) != 0U) {
        const int32_t args[1] = {scanline};
        fes_console_call_callback(console, FES_VM_ENTRY_ON_SCANLINE, args, 1U);
    }
}

void fes_video_on_sprite0_hit(mojo8_context_t* ctx, uint16_t x, uint16_t y, void* user_data) {
    (void)ctx;
    fes_console_t* console = (fes_console_t*)user_data;
    if (console->video.regs.watch_sprite0) {
        const int32_t args[2] = {x, y};
        fes_console_call_callback(console, FES_VM_ENTRY_ON_SPRITE0_HIT, args, 2U);
    }
}

void fes_video_clear_raster(fes_console_t* console) {
    fes_video_regs_t* r = &console->video.regs;
    memset(r->splits, 0, sizeof(r->splits));
    memset(r->watched_lines, 0, sizeof(r->watched_lines));
    r->watch_sprite0 = false;
}

/* Wraps any scroll value into 0..size-1. */
static uint16_t fes_wrap_scroll(int32_t value, int32_t size) {
    const int32_t rest = value % size;
    return (uint16_t)(rest < 0 ? rest + size : rest);
}

fes_status_t fes_video_set_split(
    fes_console_t* console,
    int32_t slot,
    int32_t scanline,
    int32_t scroll_x,
    int32_t scroll_y
) {
    if (!fes_below(slot, FES_RASTER_SPLIT_COUNT) ||
        (scanline != -1 && !fes_below(scanline, FES_SCREEN_HEIGHT))) {
        return FES_ERR_OUT_OF_RANGE;
    }
    fes_debug_split_t split = {false, 0U, 0U, 0U};
    if (scanline != -1) {
        split.active = true;
        split.scanline = (uint8_t)scanline;
        split.scroll_x = fes_wrap_scroll(scroll_x, FES_SCROLL_WIDTH);
        split.scroll_y = fes_wrap_scroll(scroll_y, FES_SCROLL_HEIGHT);
    }
    console->video.regs.splits[slot] = split;
    return FES_OK;
}

fes_status_t fes_video_watch_scanline(fes_console_t* console, int32_t scanline, bool enable) {
    fes_video_regs_t* r = &console->video.regs;
    if (scanline != -1 && !fes_below(scanline, FES_SCREEN_HEIGHT)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    if (enable && !fes_vm_has(console->vm, FES_VM_ENTRY_ON_SCANLINE)) {
        return FES_ERR_UNSUPPORTED;
    }
    if (scanline == -1) {
        memset(r->watched_lines, enable ? 0xFF : 0, sizeof(r->watched_lines));
        return FES_OK;
    }
    const uint8_t bit = (uint8_t)(1U << ((uint32_t)scanline % 8U));
    uint8_t* line = &r->watched_lines[scanline / 8];
    *line = (uint8_t)(enable ? (*line | bit) : (*line & ~bit));
    return FES_OK;
}

fes_status_t fes_video_watch_sprite0(fes_console_t* console, bool enable) {
    if (enable && !fes_vm_has(console->vm, FES_VM_ENTRY_ON_SPRITE0_HIT)) {
        return FES_ERR_UNSUPPORTED;
    }
    console->video.regs.watch_sprite0 = enable;
    return FES_OK;
}

/* ---- Palettes, mask ---- */

fes_status_t fes_video_set_backdrop(fes_console_t* console, int32_t color) {
    if (!fes_below(color, FES_PALETTE_SIZE)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    console->video.regs.backdrop = (uint8_t)color;
    return fes_status_from_mojo8(
        mojo8_video_set_backdrop_color(console->mojo, console->video.regs.backdrop)
    );
}

fes_status_t fes_video_set_palette(
    fes_console_t* console,
    bool obj,
    int32_t palette,
    const int32_t colors[3]
) {
    if (!fes_below(palette, FES_SUBPALETTE_COUNT)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    for (size_t i = 0U; i < 3U; ++i) {
        if (!fes_below(colors[i], FES_PALETTE_SIZE)) {
            return FES_ERR_OUT_OF_RANGE;
        }
    }
    fes_video_regs_t* r = &console->video.regs;
    uint8_t* entry = obj ? r->obj_palettes[palette] : r->bg_palettes[palette];
    for (size_t i = 0U; i < 3U; ++i) {
        entry[i + 1U] = (uint8_t)colors[i];
    }
    return fes_push_palette(console, obj, (uint32_t)palette);
}

fes_status_t fes_video_set_mask(fes_console_t* console, int32_t flags) {
    if (((uint32_t)flags & ~FES_MASK_ALL) != 0U) {
        return FES_ERR_INVALID_ARG;
    }
    console->video.regs.mask = (uint8_t)flags;
    return fes_push_mask(console);
}

/* ---- CHR banks ---- */

/* Grows the bank pool if needed. New banks are zeroed. */
static bool fes_reserve_banks(fes_video_t* v, uint32_t count) {
    if (count <= v->chr_bank_count) {
        return true;
    }
    uint8_t* chr = (uint8_t*)realloc(v->chr, (size_t)count * FES_CHR_BANK_BYTES);
    if (chr == NULL) {
        return false;
    }
    const size_t old_size = (size_t)v->chr_bank_count * FES_CHR_BANK_BYTES;
    memset(chr + old_size, 0, (size_t)count * FES_CHR_BANK_BYTES - old_size);
    v->chr = chr;
    v->chr_bank_count = count;
    return true;
}

/* Checks that banks `first`..`first + count - 1` exist, creating them in developer mode. */
static fes_status_t fes_use_banks(fes_console_t* console, int32_t first, uint64_t count) {
    if (first < 0) {
        return FES_ERR_OUT_OF_RANGE;
    }
    const uint64_t end = (uint64_t)first + count;
    if (end <= console->video.chr_bank_count) {
        return FES_OK;
    }
    if (!console->dev_mode || end > FES_CHR_BANK_COUNT_DEV) {
        return FES_ERR_OUT_OF_RANGE;
    }
    return fes_reserve_banks(&console->video, (uint32_t)end) ? FES_OK : FES_ERR_OUT_OF_MEMORY;
}

/* Brings the slots that show tiles `first`..`first + count - 1` of the bank pool up to date. */
static fes_status_t fes_refresh_tiles(fes_console_t* console, size_t first, size_t count) {
    fes_status_t status = FES_OK;
    for (uint32_t slot = 0U; slot < FES_CHR_SLOT_COUNT; ++slot) {
        const size_t slot_first =
            (size_t)console->video.regs.chr_slots[slot] * FES_CHR_BANK_TILES;
        const size_t begin = first > slot_first ? first : slot_first;
        const size_t slot_end = slot_first + FES_CHR_BANK_TILES;
        const size_t end = first + count < slot_end ? first + count : slot_end;
        for (size_t tile = begin; tile < end && status == FES_OK; ++tile) {
            status = fes_push_tile(console, slot, (uint32_t)(tile - slot_first));
        }
    }
    return status;
}

/* Whether `data` holds only valid colors. Must be checked before the bank pool grows. */
static bool fes_pixels_are_valid(const uint8_t* data, size_t size) {
    for (size_t i = 0U; i < size; ++i) {
        if (data[i] >= FES_SUBPALETTE_COLORS) {
            return false;
        }
    }
    return true;
}

/*
 * Writes validated tiles to the pool, starting at `first`, in either format. The range must exist.
 */
static fes_status_t fes_store_tiles(
    fes_console_t* console,
    size_t first,
    const uint8_t* data,
    size_t size,
    bool indexed
) {
    uint8_t* chr = console->video.chr + first * FES_TILE_BYTES;
    const size_t count = size / (indexed ? FES_TILE_PIXELS : FES_TILE_BYTES);
    if (indexed) {
        for (size_t i = 0U; i < count; ++i) {
            fes_chr_pack_tile(data + i * FES_TILE_PIXELS, chr + i * FES_TILE_BYTES);
        }
    } else {
        memcpy(chr, data, size);
    }
    return fes_refresh_tiles(console, first, count);
}

fes_status_t fes_video_load_chr(
    fes_console_t* console,
    int32_t bank,
    const uint8_t* data,
    size_t size,
    bool indexed
) {
    const size_t tile_size = indexed ? FES_TILE_PIXELS : FES_TILE_BYTES;
    if (size == 0U || size % tile_size != 0U) {
        return FES_ERR_INVALID_ARG;
    }
    if (indexed && !fes_pixels_are_valid(data, size)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    const size_t tiles = size / tile_size;
    const fes_status_t status =
        fes_use_banks(console, bank, (tiles + FES_CHR_BANK_TILES - 1U) / FES_CHR_BANK_TILES);
    if (status != FES_OK) {
        return status;
    }
    return fes_store_tiles(console, (size_t)bank * FES_CHR_BANK_TILES, data, size, indexed);
}

fes_status_t fes_video_set_chr_tile(
    fes_console_t* console,
    int32_t bank,
    int32_t tile,
    const uint8_t* data,
    size_t size
) {
    if (size != FES_TILE_BYTES && size != FES_TILE_PIXELS) {
        return FES_ERR_INVALID_ARG;
    }
    const bool indexed = size == FES_TILE_PIXELS;
    if (!fes_below(tile, FES_CHR_BANK_TILES) || (indexed && !fes_pixels_are_valid(data, size))) {
        return FES_ERR_OUT_OF_RANGE;
    }
    const fes_status_t status = fes_use_banks(console, bank, 1U);
    if (status != FES_OK) {
        return status;
    }
    const size_t index = (size_t)bank * FES_CHR_BANK_TILES + (size_t)tile;
    return fes_store_tiles(console, index, data, size, indexed);
}

fes_status_t fes_video_map_chr(
    fes_console_t* console,
    uint32_t first_slot,
    uint32_t slot_count,
    int32_t first_bank
) {
    fes_status_t status = fes_use_banks(console, first_bank, slot_count);
    for (uint32_t i = 0U; i < slot_count && status == FES_OK; ++i) {
        uint32_t* mapped = &console->video.regs.chr_slots[first_slot + i];
        const uint32_t bank = (uint32_t)first_bank + i;
        if (*mapped != bank) {
            *mapped = bank;
            status = fes_push_slot(console, first_slot + i);
        }
    }
    return status;
}

fes_status_t fes_video_set_bg_table(fes_console_t* console, int32_t table) {
    if (!fes_below(table, FES_PATTERN_TABLE_COUNT)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    console->video.regs.bg_table = (uint8_t)table;
    return fes_status_from_mojo8(mojo8_video_set_bg_pattern_table(console->mojo, (uint8_t)table));
}

fes_status_t fes_video_set_obj_table(fes_console_t* console, int32_t table) {
    if (!fes_below(table, FES_PATTERN_TABLE_COUNT)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    console->video.regs.obj_table = (uint8_t)table;
    return fes_status_from_mojo8(mojo8_video_set_obj_pattern_table(console->mojo, (uint8_t)table));
}

/* ---- Background ---- */

fes_status_t fes_video_set_mirroring(fes_console_t* console, int32_t mode) {
    if (!fes_below(mode, FES_MIRROR_SINGLE + 1U)) {
        return FES_ERR_INVALID_ARG;
    }
    console->video.regs.mirroring = (uint8_t)mode;
    /* FES_MIRROR_* and MOJO8_MIRROR_* have the same values. */
    return fes_status_from_mojo8(
        mojo8_video_set_mirroring(console->mojo, (mojo8_mirroring_t)mode)
    );
}

fes_status_t fes_video_set_scroll(fes_console_t* console, int32_t x, int32_t y) {
    fes_video_regs_t* r = &console->video.regs;
    r->scroll_x = fes_wrap_scroll(x, FES_SCROLL_WIDTH);
    r->scroll_y = fes_wrap_scroll(y, FES_SCROLL_HEIGHT);
    return fes_push_scroll(console, r->scroll_x, r->scroll_y);
}

fes_status_t fes_video_set_tile(
    fes_console_t* console,
    int32_t nametable,
    int32_t x,
    int32_t y,
    int32_t tile
) {
    if (!fes_below(nametable, FES_NAMETABLE_COUNT) || !fes_below(x, FES_NAMETABLE_COLS) ||
        !fes_below(y, FES_NAMETABLE_ROWS) || !fes_below(tile, FES_PATTERN_TABLE_TILES)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    const size_t index = (size_t)y * FES_NAMETABLE_COLS + (size_t)x;
    console->video.regs.tiles[nametable][index] = (uint8_t)tile;
    return fes_status_from_mojo8(mojo8_video_set_nametable_tile(
        console->mojo, (uint8_t)nametable, (uint16_t)x, (uint16_t)y, (uint16_t)tile
    ));
}

fes_status_t fes_video_set_attribute(
    fes_console_t* console,
    int32_t nametable,
    int32_t x,
    int32_t y,
    int32_t palette
) {
    if (!fes_below(nametable, FES_NAMETABLE_COUNT) || !fes_below(x, FES_ATTRIBUTE_COLS) ||
        !fes_below(y, FES_ATTRIBUTE_ROWS) || !fes_below(palette, FES_SUBPALETTE_COUNT)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    const size_t index = (size_t)y * FES_ATTRIBUTE_COLS + (size_t)x;
    console->video.regs.attributes[nametable][index] = (uint8_t)palette;
    return fes_status_from_mojo8(mojo8_video_set_nametable_block(
        console->mojo, (uint8_t)nametable, (uint16_t)x, (uint16_t)y, (uint8_t)palette
    ));
}

fes_status_t fes_video_write_tiles(fes_console_t* console, int32_t nametable, const uint8_t* tiles) {
    if (!fes_below(nametable, FES_NAMETABLE_COUNT)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    memcpy(console->video.regs.tiles[nametable], tiles, FES_NAMETABLE_TILES);
    return fes_push_nametable_tiles(console, (uint32_t)nametable);
}

fes_status_t fes_video_write_attributes(
    fes_console_t* console,
    int32_t nametable,
    const uint8_t* palettes
) {
    if (!fes_below(nametable, FES_NAMETABLE_COUNT)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    for (size_t i = 0U; i < FES_ATTRIBUTE_BLOCKS; ++i) {
        if (palettes[i] >= FES_SUBPALETTE_COUNT) {
            return FES_ERR_OUT_OF_RANGE;
        }
    }
    memcpy(console->video.regs.attributes[nametable], palettes, FES_ATTRIBUTE_BLOCKS);
    return fes_push_nametable_attributes(console, (uint32_t)nametable);
}

fes_status_t fes_video_clear_nametable(
    fes_console_t* console,
    int32_t nametable,
    int32_t tile,
    int32_t palette
) {
    if (!fes_below(nametable, FES_NAMETABLE_COUNT) || !fes_below(tile, FES_PATTERN_TABLE_TILES) ||
        !fes_below(palette, FES_SUBPALETTE_COUNT)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    fes_video_regs_t* r = &console->video.regs;
    memset(r->tiles[nametable], tile, FES_NAMETABLE_TILES);
    memset(r->attributes[nametable], palette, FES_ATTRIBUTE_BLOCKS);
    const fes_status_t status = fes_push_nametable_tiles(console, (uint32_t)nametable);
    return status == FES_OK ? fes_push_nametable_attributes(console, (uint32_t)nametable) : status;
}

/* ---- Sprites ---- */

fes_status_t fes_video_set_sprite_mode(fes_console_t* console, int32_t mode) {
    if (!fes_below(mode, 2U)) {
        return FES_ERR_INVALID_ARG;
    }
    console->video.regs.sprite_mode = (uint8_t)mode;
    return fes_status_from_mojo8(
        mojo8_video_set_sprite_mode(console->mojo, (mojo8_sprite_mode_t)mode)
    );
}

fes_status_t fes_video_set_sprite(
    fes_console_t* console,
    int32_t index,
    int32_t x,
    int32_t y,
    int32_t tile,
    int32_t palette,
    int32_t flags
) {
    if (((uint32_t)flags & ~FES_SPRITE_FLAGS_ALL) != 0U) {
        return FES_ERR_INVALID_ARG;
    }
    /* Positions right of or below the screen are fine; MOJO-8 cannot express negative ones. */
    if (!fes_below(index, FES_SPRITE_COUNT) || !fes_below(x, UINT16_MAX) ||
        !fes_below(y, FES_SPRITE_HIDDEN_Y) || !fes_below(tile, FES_PATTERN_TABLE_TILES) ||
        !fes_below(palette, FES_SUBPALETTE_COUNT)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    fes_debug_sprite_t* s = &console->video.regs.sprites[index];
    s->x = (uint16_t)x;
    s->y = (uint16_t)y;
    s->tile = (uint8_t)tile;
    s->palette = (uint8_t)palette;
    s->flags = (uint8_t)flags;
    return fes_push_sprite(console, (uint32_t)index);
}

fes_status_t fes_video_hide_sprite(fes_console_t* console, int32_t index) {
    if (!fes_below(index, FES_SPRITE_COUNT)) {
        return FES_ERR_OUT_OF_RANGE;
    }
    console->video.regs.sprites[index].y = FES_SPRITE_HIDDEN_Y;
    return fes_push_sprite(console, (uint32_t)index);
}

fes_status_t fes_video_clear_sprites(fes_console_t* console) {
    fes_debug_sprite_t hidden;
    memset(&hidden, 0, sizeof(hidden));
    hidden.y = FES_SPRITE_HIDDEN_Y;
    for (uint32_t i = 0U; i < FES_SPRITE_COUNT; ++i) {
        console->video.regs.sprites[i] = hidden;
    }
    return fes_status_from_mojo8(mojo8_video_clear_sprites(console->mojo));
}

/* ---- State ---- */

void fes_video_write_state(const fes_video_t* video, fes_writer_t* w) {
    const fes_video_regs_t* r = &video->regs;
    fes_put_u8(w, r->backdrop);
    fes_put_bytes(w, r->bg_palettes, sizeof(r->bg_palettes));
    fes_put_bytes(w, r->obj_palettes, sizeof(r->obj_palettes));
    fes_put_u8(w, r->mask);
    fes_put_u8(w, r->status);
    fes_put_u8(w, r->mirroring);
    fes_put_u8(w, r->bg_table);
    fes_put_u8(w, r->obj_table);
    fes_put_u8(w, r->sprite_mode);
    fes_put_u16(w, r->scroll_x);
    fes_put_u16(w, r->scroll_y);
    fes_put_bytes(w, r->tiles, sizeof(r->tiles));
    fes_put_bytes(w, r->attributes, sizeof(r->attributes));
    for (size_t i = 0U; i < FES_SPRITE_COUNT; ++i) {
        const fes_debug_sprite_t* s = &r->sprites[i];
        fes_put_u16(w, s->x);
        fes_put_u16(w, s->y);
        fes_put_u8(w, s->tile);
        fes_put_u8(w, s->palette);
        fes_put_u8(w, s->flags);
    }
    for (size_t i = 0U; i < FES_RASTER_SPLIT_COUNT; ++i) {
        const fes_debug_split_t* split = &r->splits[i];
        fes_put_bool(w, split->active);
        fes_put_u8(w, split->scanline);
        fes_put_u16(w, split->scroll_x);
        fes_put_u16(w, split->scroll_y);
    }
    fes_put_bytes(w, r->watched_lines, sizeof(r->watched_lines));
    fes_put_bool(w, r->watch_sprite0);
    fes_put_u32(w, video->chr_bank_count);
    for (size_t i = 0U; i < FES_CHR_SLOT_COUNT; ++i) {
        fes_put_u32(w, r->chr_slots[i]);
    }
    fes_put_bytes(w, video->chr, (size_t)video->chr_bank_count * FES_CHR_BANK_BYTES);
}

static void fes_get_bytes_below(fes_reader_t* r, uint8_t* out, size_t size, uint8_t limit) {
    fes_get_bytes(r, out, size);
    uint8_t bad = 0U;
    for (size_t i = 0U; i < size; ++i) {
        bad = (uint8_t)(bad | (out[i] >= limit ? 1U : 0U));
    }
    fes_require(r, bad == 0U);
}

void fes_video_read_state(fes_reader_t* r, bool dev_mode, fes_video_snapshot_t* out) {
    fes_video_regs_t* regs = &out->regs;
    memset(regs, 0, sizeof(*regs));
    regs->backdrop = fes_get_u8_max(r, FES_PALETTE_SIZE - 1U);
    for (size_t i = 0U; i < FES_SUBPALETTE_COUNT; ++i) {
        fes_get_bytes_below(r, regs->bg_palettes[i], FES_SUBPALETTE_COLORS, FES_PALETTE_SIZE);
    }
    for (size_t i = 0U; i < FES_SUBPALETTE_COUNT; ++i) {
        fes_get_bytes_below(r, regs->obj_palettes[i], FES_SUBPALETTE_COLORS, FES_PALETTE_SIZE);
    }
    regs->mask = fes_get_u8_max(r, FES_MASK_ALL);
    regs->status =
        fes_get_u8_max(r, FES_VIDEO_STATUS_SPRITE0_HIT | FES_VIDEO_STATUS_SPRITE_OVERFLOW);
    regs->mirroring = fes_get_u8_max(r, FES_MIRROR_SINGLE);
    regs->bg_table = fes_get_u8_max(r, FES_PATTERN_TABLE_COUNT - 1U);
    regs->obj_table = fes_get_u8_max(r, FES_PATTERN_TABLE_COUNT - 1U);
    regs->sprite_mode = fes_get_u8_max(r, 1U);
    regs->scroll_x = fes_get_u16(r);
    regs->scroll_y = fes_get_u16(r);
    fes_require(r, regs->scroll_x < FES_SCROLL_WIDTH && regs->scroll_y < FES_SCROLL_HEIGHT);
    fes_get_bytes(r, regs->tiles, sizeof(regs->tiles));
    for (size_t i = 0U; i < FES_NAMETABLE_COUNT; ++i) {
        fes_get_bytes_below(r, regs->attributes[i], FES_ATTRIBUTE_BLOCKS, FES_SUBPALETTE_COUNT);
    }
    for (size_t i = 0U; i < FES_SPRITE_COUNT; ++i) {
        fes_debug_sprite_t* s = &regs->sprites[i];
        s->x = fes_get_u16(r);
        s->y = fes_get_u16(r);
        s->tile = fes_get_u8(r);
        s->palette = fes_get_u8_max(r, FES_SUBPALETTE_COUNT - 1U);
        s->flags = fes_get_u8_max(r, FES_SPRITE_FLAGS_ALL);
    }
    for (size_t i = 0U; i < FES_RASTER_SPLIT_COUNT; ++i) {
        fes_debug_split_t* split = &regs->splits[i];
        split->active = fes_get_bool(r);
        split->scanline = fes_get_u8_max(r, FES_SCREEN_HEIGHT - 1U);
        split->scroll_x = fes_get_u16(r);
        split->scroll_y = fes_get_u16(r);
        fes_require(
            r, split->scroll_x < FES_SCROLL_WIDTH && split->scroll_y < FES_SCROLL_HEIGHT
        );
    }
    fes_get_bytes(r, regs->watched_lines, sizeof(regs->watched_lines));
    regs->watch_sprite0 = fes_get_bool(r);

    out->chr_bank_count = fes_get_u32(r);
    fes_require(
        r,
        out->chr_bank_count == FES_CHR_BANK_COUNT ||
            (dev_mode && out->chr_bank_count > FES_CHR_BANK_COUNT &&
             out->chr_bank_count <= FES_CHR_BANK_COUNT_DEV)
    );
    for (size_t i = 0U; i < FES_CHR_SLOT_COUNT; ++i) {
        regs->chr_slots[i] = fes_get_u32(r);
        fes_require(r, regs->chr_slots[i] < out->chr_bank_count);
    }
    out->chr = r->ok ? fes_get_span(r, (size_t)out->chr_bank_count * FES_CHR_BANK_BYTES) : NULL;
}

bool fes_video_prepare_state(const fes_video_t* video, fes_video_snapshot_t* snapshot) {
    if (snapshot->chr_bank_count == video->chr_bank_count) {
        return true;
    }
    snapshot->block = (uint8_t*)malloc((size_t)snapshot->chr_bank_count * FES_CHR_BANK_BYTES);
    return snapshot->block != NULL;
}

void fes_video_discard_state(fes_video_snapshot_t* snapshot) {
    free(snapshot->block);
    snapshot->block = NULL;
}

void fes_video_apply_state(fes_console_t* console, fes_video_snapshot_t* snapshot) {
    fes_video_t* v = &console->video;
    if (snapshot->block != NULL) {
        free(v->chr);
        v->chr = snapshot->block;
        v->chr_bank_count = snapshot->chr_bank_count;
        snapshot->block = NULL;
    }
    v->regs = snapshot->regs;
    memcpy(v->chr, snapshot->chr, (size_t)v->chr_bank_count * FES_CHR_BANK_BYTES);
    (void)fes_push_all(console);
}
