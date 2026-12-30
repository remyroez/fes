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

bool fes_debug_get_video(const fes_console_t* console, fes_debug_video_t* out) {
    if (console == NULL || out == NULL) {
        return false;
    }
    const fes_video_regs_t* r = &console->video.regs;
    out->backdrop = r->backdrop;
    memcpy(out->bg_palettes, r->bg_palettes, sizeof(out->bg_palettes));
    memcpy(out->obj_palettes, r->obj_palettes, sizeof(out->obj_palettes));
    out->mask = r->mask;
    out->status = r->status;
    out->mirroring = r->mirroring;
    out->bg_table = r->bg_table;
    out->obj_table = r->obj_table;
    out->tall_sprites = r->sprite_mode != 0U;
    out->scroll_x = r->scroll_x;
    out->scroll_y = r->scroll_y;
    memcpy(out->tiles, r->tiles, sizeof(out->tiles));
    memcpy(out->attributes, r->attributes, sizeof(out->attributes));
    memcpy(out->sprites, r->sprites, sizeof(out->sprites));
    memcpy(out->chr_slots, r->chr_slots, sizeof(out->chr_slots));
    out->chr_bank_count = console->video.chr_bank_count;
    memcpy(out->splits, r->splits, sizeof(out->splits));
    return true;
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
    for (size_t tile = 0U; tile < FES_PATTERN_TABLE_TILES; ++tile) {
        const size_t slot = table * 4U + tile / FES_CHR_BANK_TILES;
        const size_t index = (size_t)console->video.regs.chr_slots[slot] * FES_CHR_BANK_TILES +
                             tile % FES_CHR_BANK_TILES;
        fes_chr_unpack_tile(
            console->video.chr + index * FES_TILE_BYTES, out + tile * FES_TILE_PIXELS
        );
    }
    return true;
}

/* ---- APU ---- */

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
    out->dmc_active = mojo8_audio_dmc_is_active(console->mojo, 0U);
    out->channels[FES_APU_DMC].enabled = out->dmc_active; /* Samples end by themselves. */
    out->dmc_level = a->dmc_level;
    out->bgm_playing = a->bgm.active;
    out->bgm_paused = a->bgm_paused;
    out->bgm_song = a->bgm.id;
    for (size_t i = 0U; i < FES_SFX_VOICE_COUNT; ++i) {
        out->sfx_active_count += a->sfx[i].active ? 1U : 0U;
    }
    out->sfx_bank_bytes = a->banks[FES_SOUND_SFX].size;
    out->bgm_bank_bytes = a->banks[FES_SOUND_BGM].size;
    return true;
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
