#include "internal.h"

/* ---- Log ---- */

void fes_console_log(fes_console_t* console, bool from_console, const uint8_t* text, size_t size) {
    fes_debug_log_entry_t* entry = &console->log[console->log_total % FES_DEBUG_LOG_ENTRIES];
    entry->sequence = console->log_total++;
    entry->frame = console->frame_count;
    entry->from_console = from_console;
    entry->length = fes_utf8_copy(entry->text, sizeof(entry->text), text, size);
    const fes_host_callbacks_t* host = &console->config.callbacks;
    if (host->on_log != NULL) {
        host->on_log(entry->text, entry->length, host->user_data);
    }
}

size_t fes_debug_get_log_count(const fes_console_t* console) {
    if (console == NULL) {
        return 0U;
    }
    return console->log_total < FES_DEBUG_LOG_ENTRIES ? (size_t)console->log_total
                                                      : FES_DEBUG_LOG_ENTRIES;
}

const fes_debug_log_entry_t* fes_debug_get_log(const fes_console_t* console, size_t index) {
    const size_t count = fes_debug_get_log_count(console);
    if (index >= count) {
        return NULL;
    }
    return &console->log[(console->log_total - count + index) % FES_DEBUG_LOG_ENTRIES];
}

/* ---- PPU ---- */

static bool fes_get_nametable(
    const mojo8_context_t* mojo,
    size_t nametable,
    uint8_t tiles[FES_NAMETABLE_TILES],
    uint8_t attributes[FES_ATTRIBUTE_BLOCKS]
) {
    uint16_t indices[FES_NAMETABLE_TILES];
    if (mojo8_video_read_nametable_tiles(
            mojo, (uint8_t)nametable, indices, FES_NAMETABLE_TILES
        ) != MOJO8_OK) {
        return false;
    }
    for (size_t i = 0U; i < FES_NAMETABLE_TILES; ++i) {
        tiles[i] = (uint8_t)indices[i]; /* Below FES_PATTERN_TABLE_TILES. */
    }
    return mojo8_video_read_nametable_blocks(
               mojo, (uint8_t)nametable, attributes, FES_ATTRIBUTE_BLOCKS
           ) == MOJO8_OK;
}

bool fes_debug_get_video(const fes_console_t* console, fes_debug_video_t* out) {
    if (console == NULL || out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    const mojo8_context_t* mojo = console->mojo;
    mojo8_video_registers_t registers;
    mojo8_video_mask_t mask;
    if (mojo8_video_get_registers(mojo, &registers) != MOJO8_OK ||
        mojo8_video_get_mask(mojo, &mask) != MOJO8_OK) {
        return false;
    }
    out->backdrop = registers.backdrop_color;
    out->mask = (uint8_t)((mask.show_bg ? FES_VIDEO_SHOW_BG : 0U) |
                          (mask.show_sprites ? FES_VIDEO_SHOW_SPRITES : 0U) |
                          (mask.clip_bg_left ? FES_VIDEO_CLIP_BG_LEFT : 0U) |
                          (mask.clip_sprites_left ? FES_VIDEO_CLIP_SPRITES_LEFT : 0U));
    out->status = fes_video_live_status(console);
    out->mirroring = (uint8_t)registers.mirroring; /* FES_MIRROR_* has the same values. */
    out->bg_table = registers.bg_pattern_table;
    out->obj_table = registers.obj_pattern_table;
    out->tall_sprites = registers.sprite_mode == MOJO8_SPRITE_MODE_8X16;

    bool ok = true;
    for (size_t i = 0U; i < FES_SUBPALETTE_COUNT; ++i) {
        ok = ok &&
             mojo8_video_get_bg_palette(
                 mojo, (uint8_t)i, out->bg_palettes[i], FES_SUBPALETTE_COLORS
             ) == MOJO8_OK &&
             mojo8_video_get_obj_palette(
                 mojo, (uint8_t)i, out->obj_palettes[i], FES_SUBPALETTE_COLORS
             ) == MOJO8_OK;
    }
    for (size_t i = 0U; i < FES_NAMETABLE_COUNT; ++i) {
        ok = ok && fes_get_nametable(mojo, i, out->tiles[i], out->attributes[i]);
    }
    for (size_t i = 0U; i < FES_SPRITE_COUNT && ok; ++i) {
        mojo8_sprite_t sprite;
        ok = mojo8_video_get_sprite(mojo, (uint16_t)i, &sprite) == MOJO8_OK;
        if (ok) {
            fes_debug_sprite_t* s = &out->sprites[i];
            s->x = sprite.x;
            s->y = sprite.y;
            s->tile = (uint8_t)sprite.tile_index;
            s->palette = sprite.palette;
            s->flags = sprite.flags;
        }
    }

    const fes_video_regs_t* r = &console->video.regs;
    out->scroll_x = r->scroll_x;
    out->scroll_y = r->scroll_y;
    memcpy(out->chr_slots, r->chr_slots, sizeof(out->chr_slots));
    out->chr_bank_count = console->video.chr_bank_count;
    memcpy(out->splits, r->splits, sizeof(out->splits));
    return ok;
}

bool fes_debug_get_chr_bank(
    const fes_console_t* console,
    uint32_t bank,
    uint8_t out[FES_CHR_BANK_BYTES]
) {
    if (console == NULL || out == NULL || bank >= console->video.chr_bank_count) {
        return false;
    }
    memcpy(out, console->video.chr + (size_t)bank * FES_CHR_BANK_BYTES, FES_CHR_BANK_BYTES);
    return true;
}

bool fes_debug_get_pattern_table(
    const fes_console_t* console,
    uint32_t table,
    uint8_t out[FES_PATTERN_TABLE_TILES * FES_TILE_PIXELS]
) {
    if (console == NULL || out == NULL || table >= FES_PATTERN_TABLE_COUNT) {
        return false;
    }
    bool ok = true;
    for (size_t tile = 0U; tile < FES_PATTERN_TABLE_TILES && ok; ++tile) {
        ok = mojo8_video_get_pattern_tile(
                 console->mojo, (uint8_t)table, (uint16_t)tile, out + tile * FES_TILE_PIXELS,
                 FES_TILE_PIXELS
             ) == MOJO8_OK;
    }
    return ok;
}

/* ---- APU ---- */

/* Fills in the live half of every channel. */
static bool fes_get_live_channels(const mojo8_context_t* mojo, fes_debug_audio_t* out) {
    for (size_t i = FES_APU_PULSE1; i <= FES_APU_PULSE2; ++i) {
        mojo8_pulse_status_t pulse;
        if (mojo8_audio_get_pulse_status(mojo, (uint8_t)i, &pulse) != MOJO8_OK) {
            return false;
        }
        fes_debug_channel_t* d = &out->channels[i];
        d->audible = pulse.audible;
        d->period_muted = pulse.period_muted;
        d->live_period = pulse.timer_period;
        d->live_volume = pulse.volume;
        d->envelope_decay = pulse.envelope_decay;
        d->length_remaining = pulse.length_remaining;
        d->current_level = pulse.current_level;
    }

    mojo8_triangle_status_t triangle;
    mojo8_noise_status_t noise;
    mojo8_dmc_status_t dmc;
    if (mojo8_audio_get_triangle_status(mojo, 0U, &triangle) != MOJO8_OK ||
        mojo8_audio_get_noise_status(mojo, 0U, &noise) != MOJO8_OK ||
        mojo8_audio_get_dmc_status(mojo, 0U, &dmc) != MOJO8_OK) {
        return false;
    }
    fes_debug_channel_t* d = &out->channels[FES_APU_TRIANGLE];
    d->audible = triangle.running;
    d->live_period = triangle.timer_period;
    d->length_remaining = triangle.length_remaining;
    d->linear_remaining = triangle.linear_remaining;
    d->current_level = triangle.current_level;

    d = &out->channels[FES_APU_NOISE];
    d->audible = noise.audible;
    d->live_period = noise.timer_period;
    d->live_volume = noise.volume;
    d->envelope_decay = noise.envelope_decay;
    d->length_remaining = noise.length_remaining;
    d->current_level = noise.current_level;

    d = &out->channels[FES_APU_DMC];
    d->enabled = dmc.active; /* Samples end by themselves. */
    d->audible = dmc.active;
    d->live_period = dmc.timer_period;
    d->current_level = dmc.level;
    d->dmc_bytes_remaining = (uint16_t)dmc.bytes_remaining; /* At most FES_DMC_MEMORY_BYTES. */
    out->dmc_active = dmc.active;
    out->dmc_level = dmc.level;
    return true;
}

bool fes_debug_get_audio(const fes_console_t* console, fes_debug_audio_t* out) {
    if (console == NULL || out == NULL) {
        return false;
    }
    const fes_audio_t* a = &console->audio;
    memset(out, 0, sizeof(*out));
    for (size_t i = 0U; i < FES_APU_CHANNEL_COUNT; ++i) {
        const fes_channel_t* c = &a->channels[i];
        fes_debug_channel_t* d = &out->channels[i];
        d->owner = (fes_apu_owner_t)c->owner;
        d->enabled = c->regs.enabled;
        d->period = c->regs.period;
        d->duty = c->regs.duty;
        d->vol_env = c->regs.vol_env;
        d->sweep = c->regs.sweep;
        d->linear = c->regs.linear;
        d->length = c->regs.length;
        d->dmc_offset = c->regs.dmc_offset;
        d->dmc_length = c->regs.dmc_length;
        d->dmc_flags = c->regs.dmc_flags;
    }
    out->bgm_playing = a->bgm.active;
    out->bgm_paused = a->bgm_paused;
    out->bgm_song = a->bgm.id;
    for (size_t i = 0U; i < FES_SFX_VOICE_COUNT; ++i) {
        out->sfx_active_count += a->sfx[i].active ? 1U : 0U;
    }
    out->sfx_bank_bytes = a->banks[FES_SOUND_SFX].size;
    out->bgm_bank_bytes = a->banks[FES_SOUND_BGM].size;
    return fes_get_live_channels(console->mojo, out);
}

bool fes_debug_get_dmc_memory(const fes_console_t* console, uint8_t out[FES_DMC_MEMORY_BYTES]) {
    if (console == NULL || out == NULL) {
        return false;
    }
    memcpy(out, console->audio.dmc_memory, FES_DMC_MEMORY_BYTES);
    return true;
}

void fes_console_push_pcm_history(fes_console_t* console) {
    for (size_t i = 0U; i < FES_AUDIO_FRAMES_PER_STEP; ++i) {
        memcpy(
            &console->pcm_history[console->pcm_history_pos * FES_AUDIO_OUTPUT_CHANNELS],
            &console->pcm[i * FES_AUDIO_OUTPUT_CHANNELS],
            FES_AUDIO_OUTPUT_CHANNELS * sizeof(console->pcm[0])
        );
        console->pcm_history_pos = (console->pcm_history_pos + 1U) % FES_DEBUG_PCM_HISTORY_FRAMES;
    }
    console->pcm_history_count += FES_AUDIO_FRAMES_PER_STEP;
    if (console->pcm_history_count > FES_DEBUG_PCM_HISTORY_FRAMES) {
        console->pcm_history_count = FES_DEBUG_PCM_HISTORY_FRAMES;
    }
}

size_t fes_debug_get_pcm_history(const fes_console_t* console, int16_t* out, size_t max_frames) {
    if (console == NULL || out == NULL) {
        return 0U;
    }
    const size_t count =
        max_frames < console->pcm_history_count ? max_frames : console->pcm_history_count;
    const size_t start = console->pcm_history_pos + FES_DEBUG_PCM_HISTORY_FRAMES - count;
    for (size_t i = 0U; i < count; ++i) {
        const size_t from = (start + i) % FES_DEBUG_PCM_HISTORY_FRAMES;
        memcpy(
            &out[i * FES_AUDIO_OUTPUT_CHANNELS],
            &console->pcm_history[from * FES_AUDIO_OUTPUT_CHANNELS],
            FES_AUDIO_OUTPUT_CHANNELS * sizeof(out[0])
        );
    }
    return count;
}

/* ---- WebAssembly and system ---- */

bool fes_debug_get_system(const fes_console_t* console, fes_debug_system_t* out) {
    if (console == NULL || out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->frame_count = console->frame_count;
    out->prng_state = console->prng;
    memcpy(out->held, console->held, sizeof(out->held));
    out->faulted = console->faulted;
    out->save_size = console->save.size;
    const int32_t limit = fes_console_frame_limit(console);
    out->frame_instruction_budget = limit < 0 ? 0U : (uint64_t)limit;
    if (console->vm != NULL) {
        fes_vm_info_t info;
        fes_vm_get_info(console->vm, &info);
        out->memory_pages = info.pages;
        out->memory_max_pages = info.max_pages;
        out->globals_bytes = info.globals_bytes;
        out->state_size = fes_state_size(console);
    }
    return true;
}

bool fes_debug_read_memory(const fes_console_t* console, uint32_t address, void* out, size_t size) {
    if (console == NULL || out == NULL || console->vm == NULL || size > UINT32_MAX) {
        return false;
    }
    const uint32_t length = (uint32_t)size;
    int32_t raw_address;
    int32_t raw_length;
    memcpy(&raw_address, &address, sizeof(raw_address));
    memcpy(&raw_length, &length, sizeof(raw_length));
    const uint8_t* data = fes_vm_span(console->vm, raw_address, raw_length);
    if (data == NULL) {
        return false;
    }
    memcpy(out, data, size);
    return true;
}
