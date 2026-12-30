/*
 * The "fes" import module: docs/spec.md section 4. Arguments arrive as raw i32 values from an
 * untrusted cartridge. The functions called from here validate them; pointers are resolved with
 * fes_vm_span().
 */

#include "internal.h"

/* Every binding has this signature, whether it needs both parameters or not. */
#define FES_BINDING(name) static int64_t name(fes_console_t* console, const int32_t* args)
#define FES_UNUSED(value) ((void)(value))

/* Resolves (ptr, len) and accounts for the work of processing it. */
static uint8_t* fes_guest(fes_console_t* console, int32_t ptr, int32_t len) {
    uint8_t* data = fes_vm_span(console->vm, ptr, len);
    if (data != NULL) {
        fes_console_charge(console, (uint32_t)len);
    }
    return data;
}

/* ---- System and input ---- */

FES_BINDING(fes_bind_frame_count) {
    FES_UNUSED(args);
    return (int64_t)console->frame_count;
}

static int64_t fes_buttons(const uint8_t buttons[FES_PLAYER_COUNT], int32_t player) {
    return player < 0 || player >= (int32_t)FES_PLAYER_COUNT ? FES_ERR_OUT_OF_RANGE
                                                             : buttons[player];
}

FES_BINDING(fes_bind_btn_held) {
    return fes_buttons(console->held, args[0]);
}

FES_BINDING(fes_bind_btn_pressed) {
    return fes_buttons(console->pressed, args[0]);
}

FES_BINDING(fes_bind_btn_released) {
    return fes_buttons(console->released, args[0]);
}

FES_BINDING(fes_bind_rand_u32) {
    FES_UNUSED(args);
    return fes_console_random(console);
}

FES_BINDING(fes_bind_rand_seed) {
    fes_console_seed_random(console, (uint32_t)args[0]);
    return FES_OK;
}

FES_BINDING(fes_bind_log) {
    const uint8_t* text = fes_guest(console, args[0], args[1]);
    if (text != NULL) {
        fes_console_log(console, false, text, (uint32_t)args[1]);
    }
    return FES_OK;
}

/* ---- Palettes, mask, status ---- */

FES_BINDING(fes_bind_pal_set_backdrop) {
    return fes_video_set_backdrop(console, args[0]);
}

FES_BINDING(fes_bind_pal_set_bg) {
    return fes_video_set_palette(console, false, args[0], &args[1]);
}

FES_BINDING(fes_bind_pal_set_obj) {
    return fes_video_set_palette(console, true, args[0], &args[1]);
}

FES_BINDING(fes_bind_video_set_mask) {
    return fes_video_set_mask(console, args[0]);
}

FES_BINDING(fes_bind_video_get_status) {
    FES_UNUSED(args);
    return fes_video_get_status(console);
}

/* ---- CHR banks ---- */

static int64_t fes_load_chr(fes_console_t* console, const int32_t* args, bool indexed) {
    const uint8_t* data = fes_guest(console, args[1], args[2]);
    return data == NULL
               ? FES_ERR_FAULT
               : fes_video_load_chr(console, args[0], data, (uint32_t)args[2], indexed);
}

FES_BINDING(fes_bind_chr_load_bank_2bpp) {
    return fes_load_chr(console, args, false);
}

FES_BINDING(fes_bind_chr_load_bank_indexed) {
    return fes_load_chr(console, args, true);
}

FES_BINDING(fes_bind_chr_set_tile) {
    const uint8_t* data = fes_guest(console, args[2], args[3]);
    return data == NULL
               ? FES_ERR_FAULT
               : fes_video_set_chr_tile(console, args[0], args[1], data, (uint32_t)args[3]);
}

FES_BINDING(fes_bind_chr_map_1k) {
    if (args[0] < 0 || args[0] >= (int32_t)FES_CHR_SLOT_COUNT) {
        return FES_ERR_OUT_OF_RANGE;
    }
    return fes_video_map_chr(console, (uint32_t)args[0], 1U, args[1]);
}

FES_BINDING(fes_bind_chr_map_4k) {
    if (args[0] < 0 || args[0] >= (int32_t)FES_PATTERN_TABLE_COUNT) {
        return FES_ERR_OUT_OF_RANGE;
    }
    return fes_video_map_chr(console, (uint32_t)args[0] * 4U, 4U, args[1]);
}

FES_BINDING(fes_bind_chr_set_bg_table) {
    return fes_video_set_bg_table(console, args[0]);
}

FES_BINDING(fes_bind_chr_set_obj_table) {
    return fes_video_set_obj_table(console, args[0]);
}

/* ---- Background ---- */

FES_BINDING(fes_bind_bg_set_mirroring) {
    return fes_video_set_mirroring(console, args[0]);
}

FES_BINDING(fes_bind_bg_set_scroll) {
    return fes_video_set_scroll(console, args[0], args[1]);
}

FES_BINDING(fes_bind_bg_set_tile) {
    return fes_video_set_tile(console, args[0], args[1], args[2], args[3]);
}

FES_BINDING(fes_bind_bg_set_attr) {
    return fes_video_set_attribute(console, args[0], args[1], args[2], args[3]);
}

FES_BINDING(fes_bind_bg_write_tiles) {
    if (args[2] != (int32_t)FES_NAMETABLE_TILES) {
        return FES_ERR_INVALID_ARG;
    }
    const uint8_t* data = fes_guest(console, args[1], args[2]);
    return data == NULL ? FES_ERR_FAULT : fes_video_write_tiles(console, args[0], data);
}

FES_BINDING(fes_bind_bg_write_attrs) {
    if (args[2] != (int32_t)FES_ATTRIBUTE_BLOCKS) {
        return FES_ERR_INVALID_ARG;
    }
    const uint8_t* data = fes_guest(console, args[1], args[2]);
    return data == NULL ? FES_ERR_FAULT : fes_video_write_attributes(console, args[0], data);
}

FES_BINDING(fes_bind_bg_clear) {
    fes_console_charge(console, FES_NAMETABLE_TILES + FES_ATTRIBUTE_BLOCKS);
    return fes_video_clear_nametable(console, args[0], args[1], args[2]);
}

/* ---- Sprites ---- */

FES_BINDING(fes_bind_spr_set_mode) {
    return fes_video_set_sprite_mode(console, args[0]);
}

FES_BINDING(fes_bind_spr_set) {
    return fes_video_set_sprite(
        console, args[0], args[1], args[2], args[3], args[4], args[5]
    );
}

FES_BINDING(fes_bind_spr_hide) {
    return fes_video_hide_sprite(console, args[0]);
}

FES_BINDING(fes_bind_spr_clear_all) {
    FES_UNUSED(args);
    return fes_video_clear_sprites(console);
}

/* ---- Raster effects ---- */

FES_BINDING(fes_bind_raster_clear) {
    FES_UNUSED(args);
    fes_video_clear_raster(console);
    return FES_OK;
}

FES_BINDING(fes_bind_raster_set_split) {
    return fes_video_set_split(console, args[0], args[1], args[2], args[3]);
}

FES_BINDING(fes_bind_raster_watch_scanline) {
    return fes_video_watch_scanline(console, args[0], args[1] != 0);
}

FES_BINDING(fes_bind_raster_watch_sprite0) {
    return fes_video_watch_sprite0(console, args[0] != 0);
}

/* ---- Sound driver ---- */

static int64_t fes_load_sound(fes_console_t* console, const int32_t* args, fes_sound_kind_t kind) {
    const uint8_t* data = fes_guest(console, args[0], args[1]);
    if (data == NULL) {
        return FES_ERR_FAULT;
    }
    /* On top of `len`: up to two more passes of validation, and filling the bank's buffer. */
    fes_console_charge(console, 3U * (size_t)FES_SOUND_BANK_MAX_BYTES);
    return fes_audio_load_bank(&console->audio, kind, data, (uint32_t)args[1]);
}

FES_BINDING(fes_bind_sfx_load_bank) {
    return fes_load_sound(console, args, FES_SOUND_SFX);
}

FES_BINDING(fes_bind_sfx_play) {
    return fes_audio_play_sfx(&console->audio, args[0], args[1]);
}

FES_BINDING(fes_bind_sfx_stop) {
    return fes_audio_stop_sfx(&console->audio, args[0]);
}

FES_BINDING(fes_bind_bgm_load) {
    return fes_load_sound(console, args, FES_SOUND_BGM);
}

FES_BINDING(fes_bind_bgm_play) {
    return fes_audio_play_bgm(&console->audio, args[0], args[1] != 0);
}

FES_BINDING(fes_bind_bgm_stop) {
    FES_UNUSED(args);
    fes_audio_stop_bgm(&console->audio);
    return FES_OK;
}

FES_BINDING(fes_bind_bgm_pause) {
    fes_audio_pause_bgm(&console->audio, args[0] != 0);
    return FES_OK;
}

/* ---- 2A03 channels ---- */

FES_BINDING(fes_bind_apu_pulse) {
    return fes_audio_direct_pulse(&console->audio, args);
}

FES_BINDING(fes_bind_apu_triangle) {
    return fes_audio_direct_triangle(&console->audio, args);
}

FES_BINDING(fes_bind_apu_noise) {
    return fes_audio_direct_noise(&console->audio, args);
}

FES_BINDING(fes_bind_apu_dmc_write) {
    const uint8_t* data = fes_guest(console, args[1], args[2]);
    return data == NULL ? FES_ERR_FAULT
                        : fes_audio_write_dmc(&console->audio, args[0], data, (uint32_t)args[2]);
}

FES_BINDING(fes_bind_apu_dmc_play) {
    return fes_audio_direct_dmc(&console->audio, args);
}

FES_BINDING(fes_bind_apu_dmc_stop) {
    FES_UNUSED(args);
    return fes_audio_stop_dmc(&console->audio);
}

FES_BINDING(fes_bind_apu_dmc_level) {
    return fes_audio_set_dmc_level(&console->audio, args[0]);
}

FES_BINDING(fes_bind_apu_dmc_active) {
    FES_UNUSED(args);
    return mojo8_audio_dmc_is_active(console->mojo, 0U) ? 1 : 0;
}

FES_BINDING(fes_bind_apu_release) {
    return fes_audio_release(&console->audio, args[0]);
}

FES_BINDING(fes_bind_apu_note_to_period) {
    FES_UNUSED(console);
    if (args[1] < 0 || args[1] > 127) {
        return FES_ERR_OUT_OF_RANGE;
    }
    const uint32_t note = (uint32_t)args[1];
    switch (args[0]) {
    case 0:
        return fes_pulse_note_period(note);
    case 1:
        return fes_triangle_note_period(note);
    case 2:
        return fes_noise_periods[note & 15U];
    case 3:
        return fes_dmc_periods[note & 15U];
    default:
        return FES_ERR_INVALID_ARG;
    }
}

/* ---- Save data ---- */

FES_BINDING(fes_bind_save_get_size) {
    FES_UNUSED(args);
    return (int64_t)console->save.size;
}

FES_BINDING(fes_bind_save_read) {
    uint8_t* out = fes_guest(console, args[1], args[2]);
    if (out == NULL) {
        return FES_ERR_FAULT;
    }
    if (args[0] < 0 || args[2] < 0) {
        return FES_ERR_OUT_OF_RANGE;
    }
    const size_t offset = (size_t)args[0];
    const size_t available = offset < console->save.size ? console->save.size - offset : 0U;
    const size_t size = (size_t)args[2] < available ? (size_t)args[2] : available;
    if (size > 0U) {
        memcpy(out, console->save.data + offset, size);
    }
    return (int64_t)size;
}

FES_BINDING(fes_bind_save_write) {
    const uint8_t* data = fes_guest(console, args[1], args[2]);
    return data == NULL ? FES_ERR_FAULT
                        : fes_save_write(console, args[0], data, (uint32_t)args[2]);
}

FES_BINDING(fes_bind_save_commit) {
    FES_UNUSED(args);
    console->save.commit_requested = true;
    return FES_OK;
}

/* ---- Table ---- */

#define FES_IN_VIDEO (FES_IN_MAIN | FES_IN(FES_PHASE_RASTER))
#define FES_IN_AUDIO (FES_IN_MAIN | FES_IN(FES_PHASE_AUDIO))

const fes_vm_binding_t fes_vm_bindings[] = {
    {"fes_frame_count", "()I", FES_IN_ANY, fes_bind_frame_count},
    {"fes_btn_held", "(i)i", FES_IN_ANY, fes_bind_btn_held},
    {"fes_btn_pressed", "(i)i", FES_IN_ANY, fes_bind_btn_pressed},
    {"fes_btn_released", "(i)i", FES_IN_ANY, fes_bind_btn_released},
    {"fes_rand_u32", "()i", FES_IN_ANY, fes_bind_rand_u32},
    {"fes_rand_seed", "(i)", FES_IN_ANY, fes_bind_rand_seed},
    {"fes_log", "(ii)", FES_IN_ANY, fes_bind_log},

    {"fes_pal_set_backdrop", "(i)i", FES_IN_VIDEO, fes_bind_pal_set_backdrop},
    {"fes_pal_set_bg", "(iiii)i", FES_IN_VIDEO, fes_bind_pal_set_bg},
    {"fes_pal_set_obj", "(iiii)i", FES_IN_VIDEO, fes_bind_pal_set_obj},
    {"fes_video_set_mask", "(i)i", FES_IN_VIDEO, fes_bind_video_set_mask},
    {"fes_video_get_status", "()i", FES_IN_ANY, fes_bind_video_get_status},

    {"fes_chr_load_bank_2bpp", "(iii)i", FES_IN_MAIN, fes_bind_chr_load_bank_2bpp},
    {"fes_chr_load_bank_indexed", "(iii)i", FES_IN_MAIN, fes_bind_chr_load_bank_indexed},
    {"fes_chr_set_tile", "(iiii)i", FES_IN_VIDEO, fes_bind_chr_set_tile},
    {"fes_chr_map_1k", "(ii)i", FES_IN_VIDEO, fes_bind_chr_map_1k},
    {"fes_chr_map_4k", "(ii)i", FES_IN_VIDEO, fes_bind_chr_map_4k},
    {"fes_chr_set_bg_table", "(i)i", FES_IN_VIDEO, fes_bind_chr_set_bg_table},
    {"fes_chr_set_obj_table", "(i)i", FES_IN_VIDEO, fes_bind_chr_set_obj_table},

    {"fes_bg_set_mirroring", "(i)i", FES_IN_MAIN, fes_bind_bg_set_mirroring},
    {"fes_bg_set_scroll", "(ii)i", FES_IN_VIDEO, fes_bind_bg_set_scroll},
    {"fes_bg_set_tile", "(iiii)i", FES_IN_MAIN, fes_bind_bg_set_tile},
    {"fes_bg_set_attr", "(iiii)i", FES_IN_MAIN, fes_bind_bg_set_attr},
    {"fes_bg_write_tiles", "(iii)i", FES_IN_MAIN, fes_bind_bg_write_tiles},
    {"fes_bg_write_attrs", "(iii)i", FES_IN_MAIN, fes_bind_bg_write_attrs},
    {"fes_bg_clear", "(iii)i", FES_IN_MAIN, fes_bind_bg_clear},

    {"fes_spr_set_mode", "(i)i", FES_IN_MAIN, fes_bind_spr_set_mode},
    {"fes_spr_set", "(iiiiii)i", FES_IN_MAIN, fes_bind_spr_set},
    {"fes_spr_hide", "(i)i", FES_IN_MAIN, fes_bind_spr_hide},
    {"fes_spr_clear_all", "()i", FES_IN_MAIN, fes_bind_spr_clear_all},

    {"fes_raster_clear", "()", FES_IN_MAIN, fes_bind_raster_clear},
    {"fes_raster_set_split", "(iiii)i", FES_IN_MAIN, fes_bind_raster_set_split},
    {"fes_raster_watch_scanline", "(ii)i", FES_IN_MAIN, fes_bind_raster_watch_scanline},
    {"fes_raster_watch_sprite0", "(i)i", FES_IN_MAIN, fes_bind_raster_watch_sprite0},

    {"fes_sfx_load_bank", "(ii)i", FES_IN_MAIN, fes_bind_sfx_load_bank},
    {"fes_sfx_play", "(ii)i", FES_IN_AUDIO, fes_bind_sfx_play},
    {"fes_sfx_stop", "(i)i", FES_IN_AUDIO, fes_bind_sfx_stop},
    {"fes_bgm_load", "(ii)i", FES_IN_MAIN, fes_bind_bgm_load},
    {"fes_bgm_play", "(ii)i", FES_IN_AUDIO, fes_bind_bgm_play},
    {"fes_bgm_stop", "()i", FES_IN_AUDIO, fes_bind_bgm_stop},
    {"fes_bgm_pause", "(i)i", FES_IN_AUDIO, fes_bind_bgm_pause},

    {"fes_apu_pulse", "(iiiiii)i", FES_IN_AUDIO, fes_bind_apu_pulse},
    {"fes_apu_triangle", "(iii)i", FES_IN_AUDIO, fes_bind_apu_triangle},
    {"fes_apu_noise", "(iiii)i", FES_IN_AUDIO, fes_bind_apu_noise},
    {"fes_apu_dmc_write", "(iii)i", FES_IN_AUDIO, fes_bind_apu_dmc_write},
    {"fes_apu_dmc_play", "(iiii)i", FES_IN_AUDIO, fes_bind_apu_dmc_play},
    {"fes_apu_dmc_stop", "()i", FES_IN_AUDIO, fes_bind_apu_dmc_stop},
    {"fes_apu_dmc_level", "(i)i", FES_IN_AUDIO, fes_bind_apu_dmc_level},
    {"fes_apu_dmc_active", "()i", FES_IN_ANY, fes_bind_apu_dmc_active},
    {"fes_apu_release", "(i)i", FES_IN_AUDIO, fes_bind_apu_release},
    {"fes_apu_note_to_period", "(ii)i", FES_IN_ANY, fes_bind_apu_note_to_period},

    {"fes_save_get_size", "()i", FES_IN_ANY, fes_bind_save_get_size},
    {"fes_save_read", "(iii)i", FES_IN_MAIN, fes_bind_save_read},
    {"fes_save_write", "(iii)i", FES_IN_MAIN, fes_bind_save_write},
    {"fes_save_commit", "()i", FES_IN_MAIN, fes_bind_save_commit},
};

const size_t fes_vm_binding_count = sizeof(fes_vm_bindings) / sizeof(fes_vm_bindings[0]);
