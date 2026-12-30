#ifndef FES_DEBUG_H
#define FES_DEBUG_H

#include "fes/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Read-only inspection for debuggers. Nothing here changes the console. The functions that fill a
 * struct return false only if an argument is NULL or invalid.
 */

/* ---- PPU ---- */

#define FES_VIDEO_SHOW_BG 0x01U
#define FES_VIDEO_SHOW_SPRITES 0x02U
#define FES_VIDEO_CLIP_BG_LEFT 0x04U
#define FES_VIDEO_CLIP_SPRITES_LEFT 0x08U

#define FES_VIDEO_STATUS_SPRITE0_HIT 0x01U
#define FES_VIDEO_STATUS_SPRITE_OVERFLOW 0x02U

#define FES_MIRROR_HORIZONTAL 0U
#define FES_MIRROR_VERTICAL 1U
#define FES_MIRROR_SINGLE 2U

#define FES_SPRITE_BEHIND_BG 0x01U
#define FES_SPRITE_FLIP_H 0x02U
#define FES_SPRITE_FLIP_V 0x04U
#define FES_SPRITE_HIDDEN_Y 0xFFFFU

typedef struct fes_debug_sprite {
    uint16_t x;
    uint16_t y; /* FES_SPRITE_HIDDEN_Y when hidden. */
    uint8_t tile;
    uint8_t palette;
    uint8_t flags; /* FES_SPRITE_* */
} fes_debug_sprite_t;

typedef struct fes_debug_split {
    bool active;
    uint8_t scanline;
    uint16_t scroll_x;
    uint16_t scroll_y;
} fes_debug_split_t;

/*
 * Register and VRAM contents, read from the PPU itself. Between frames, they are what the next frame
 * starts from. In the middle of a frame (from on_log), they are those of the scanline being drawn,
 * except for the scroll position, which is always the one that frames start with.
 */
typedef struct fes_debug_video {
    uint8_t backdrop;
    uint8_t bg_palettes[FES_SUBPALETTE_COUNT][FES_SUBPALETTE_COLORS];
    uint8_t obj_palettes[FES_SUBPALETTE_COUNT][FES_SUBPALETTE_COLORS];
    uint8_t mask;   /* FES_VIDEO_SHOW_* and FES_VIDEO_CLIP_* */
    /*
     * FES_VIDEO_STATUS_*. Between frames, the flags of the last frame. During rendering (from on_log),
     * those latched so far in the current frame, unlike what fes_video_get_status() returns.
     */
    uint8_t status;
    uint8_t mirroring;
    uint8_t bg_table;
    uint8_t obj_table;
    bool tall_sprites; /* 8x16 mode. */
    uint16_t scroll_x;
    uint16_t scroll_y;
    uint8_t tiles[FES_NAMETABLE_COUNT][FES_NAMETABLE_TILES];
    uint8_t attributes[FES_NAMETABLE_COUNT][FES_ATTRIBUTE_BLOCKS];
    fes_debug_sprite_t sprites[FES_SPRITE_COUNT];
    uint32_t chr_slots[FES_CHR_SLOT_COUNT]; /* Mapped bank of each 1 KiB slot. */
    uint32_t chr_bank_count;
    fes_debug_split_t splits[FES_RASTER_SPLIT_COUNT];
} fes_debug_video_t;

bool fes_debug_get_video(const fes_console_t* console, fes_debug_video_t* out);

/* Copies one CHR bank in 2bpp format. */
bool fes_debug_get_chr_bank(
    const fes_console_t* console,
    uint32_t bank,
    uint8_t out[FES_CHR_BANK_BYTES]
);

/* Copies an active pattern table from the PPU: tile after tile, one byte (0..3) per pixel. */
bool fes_debug_get_pattern_table(
    const fes_console_t* console,
    uint32_t table,
    uint8_t out[FES_PATTERN_TABLE_TILES * FES_TILE_PIXELS]
);

/* ---- APU ---- */

typedef enum fes_apu_channel {
    FES_APU_PULSE1 = 0,
    FES_APU_PULSE2 = 1,
    FES_APU_TRIANGLE = 2,
    FES_APU_NOISE = 3,
    FES_APU_DMC = 4
} fes_apu_channel_t;

typedef enum fes_apu_owner {
    FES_APU_OWNER_NONE = 0,
    FES_APU_OWNER_DIRECT = 1, /* The cartridge, through fes_apu_*(). */
    FES_APU_OWNER_SFX = 2,
    FES_APU_OWNER_BGM = 3
} fes_apu_owner_t;

typedef struct fes_debug_channel {
    fes_apu_owner_t owner;

    /* Last values written to the channel, packed like the arguments of fes_apu_*() in sdk/c/fes.h. */
    bool enabled; /* DMC: whether a sample is playing. */
    uint16_t period;
    uint8_t duty;      /* Pulse: 0..3. Noise: 1 in short mode. */
    uint8_t vol_env;   /* Pulse and noise: volume and envelope bits. */
    uint8_t sweep;     /* Pulse. */
    uint16_t linear;   /* Triangle: linear counter bits. */
    uint16_t length;   /* Length counter bits. */
    uint16_t dmc_offset;
    uint16_t dmc_length;
    uint8_t dmc_flags;

    /*
     * What the APU makes of them right now. Fields that a channel does not have are 0. The length and
     * linear counters run even if the channel ignores them.
     */
    bool audible;      /* Producing sound, whatever the current step of the waveform. */
    bool period_muted; /* Pulse: silenced by a period below 8 or the target of the sweep. */
    uint16_t live_period;     /* Pulse: includes changes by the sweep. */
    uint8_t live_volume;      /* Pulse and noise: 0..15, constant or from the envelope. */
    uint8_t envelope_decay;   /* Pulse and noise: 0..15, even if the volume is constant. */
    uint8_t length_remaining; /* All but DMC, in 1/120 s. */
    uint8_t linear_remaining; /* Triangle, in 1/240 s. */
    uint8_t current_level;    /* DAC input at this moment: 0..15, DMC: 0..127. */
    uint16_t dmc_bytes_remaining; /* 0 if no sample is playing. */
} fes_debug_channel_t;

typedef struct fes_debug_audio {
    fes_debug_channel_t channels[FES_APU_CHANNEL_COUNT];
    bool dmc_active;
    uint8_t dmc_level; /* The DAC at this moment, 0..127. Playback moves it. */
    bool bgm_playing;
    bool bgm_paused;
    uint32_t bgm_song;
    uint32_t sfx_active_count;
    uint32_t sfx_bank_bytes;
    uint32_t bgm_bank_bytes;
} fes_debug_audio_t;

bool fes_debug_get_audio(const fes_console_t* console, fes_debug_audio_t* out);

/* Copies the DMC sample RAM as last written by the cartridge. */
bool fes_debug_get_dmc_memory(const fes_console_t* console, uint8_t out[FES_DMC_MEMORY_BYTES]);

#define FES_DEBUG_PCM_HISTORY_FRAMES 4410U /* 0.1 s */

/*
 * Copies the most recent stereo PCM, oldest frame first, and returns the number of frames copied.
 * The history restarts when a cartridge or state is loaded.
 */
size_t fes_debug_get_pcm_history(const fes_console_t* console, int16_t* out, size_t max_frames);

/* ---- WebAssembly and system ---- */

typedef struct fes_debug_system {
    uint64_t frame_count;
    uint64_t prng_state;
    uint8_t held[FES_PLAYER_COUNT];
    bool faulted;
    uint32_t memory_pages; /* Linear memory, in 64 KiB pages. */
    uint32_t memory_max_pages;
    uint32_t globals_bytes;
    size_t state_size;
    size_t save_size;
    uint64_t frame_instruction_budget; /* 0 if unlimited. */
} fes_debug_system_t;

bool fes_debug_get_system(const fes_console_t* console, fes_debug_system_t* out);

/* Copies linear memory. Returns false, copying nothing, if any byte is out of bounds. */
bool fes_debug_read_memory(const fes_console_t* console, uint32_t address, void* out, size_t size);

/* ---- Log: the last FES_DEBUG_LOG_ENTRIES messages of the cartridge and the console ---- */

#define FES_DEBUG_LOG_ENTRIES 256U
#define FES_DEBUG_LOG_TEXT_MAX 240U /* Longer messages are cut at a character boundary. */

typedef struct fes_debug_log_entry {
    uint64_t sequence; /* Counts all messages since the console was created. */
    uint64_t frame;
    bool from_console; /* false: written by the cartridge with fes_log(). */
    size_t length;
    char text[FES_DEBUG_LOG_TEXT_MAX + 1U];
} fes_debug_log_entry_t;

size_t fes_debug_get_log_count(const fes_console_t* console);
/* `index` 0 is the oldest retained message. Returns NULL if out of range. */
const fes_debug_log_entry_t* fes_debug_get_log(const fes_console_t* console, size_t index);

#ifdef __cplusplus
}
#endif

#endif /* FES_DEBUG_H */
