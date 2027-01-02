#ifndef FES_INTERNAL_H
#define FES_INTERNAL_H

#include "fes/fes.h"

#include <mojo8/mojo8.h>

#include <string.h>

/* ---- Hashes and byte streams (hash.c) ---- */

#define FES_SHA256_BYTES 32U

void fes_sha256(const void* data, size_t size, uint8_t out[FES_SHA256_BYTES]);

/* IEEE 802.3 CRC-32. Pass 0 to start, or a previous result to continue. */
uint32_t fes_crc32(uint32_t crc, const void* data, size_t size);

/*
 * Copies `size` bytes as null-terminated UTF-8 into `out`, replacing invalid bytes with '?' and
 * cutting at a character boundary. Returns the copied length.
 */
size_t fes_utf8_copy(char* out, size_t out_size, const uint8_t* in, size_t size);

/*
 * ---- Checked sizes (hash.c) ----
 *
 * Sizes of states are added up in 64 bits and compared with a limit that the caller passes, so that
 * 32-bit hosts cannot wrap around and tests can use any limit on every host. On failure, `total` is
 * unchanged. fes_wamr_shim.h repeats these two declarations.
 */

/* Adds `size` to `total` unless the sum would exceed `max`. */
bool fes_size_add(uint64_t* total, uint64_t size, uint64_t max);
/* Adds what a table takes in a state: its current size, then `capacity` elements, all u32. */
bool fes_size_add_table(uint64_t* total, uint32_t capacity, uint64_t max);

/*
 * Little-endian serializer. With `out` NULL it only counts. Otherwise the caller has made sure that
 * everything fits. `pos` stays at UINT64_MAX instead of wrapping around.
 */
typedef struct fes_writer {
    uint8_t* out;
    uint64_t pos;
} fes_writer_t;

/* Skips `size` bytes and returns where to write them, or NULL when only counting. */
uint8_t* fes_put_span(fes_writer_t* w, uint64_t size);
void fes_put_bytes(fes_writer_t* w, const void* data, size_t size);
void fes_put_zeros(fes_writer_t* w, size_t size);
void fes_put_u8(fes_writer_t* w, uint8_t value);
void fes_put_bool(fes_writer_t* w, bool value);
void fes_put_u16(fes_writer_t* w, uint16_t value);
void fes_put_u32(fes_writer_t* w, uint32_t value);
void fes_put_u64(fes_writer_t* w, uint64_t value);

/* Reads past the end return 0 and clear `ok`, as does fes_require() with a false condition. */
typedef struct fes_reader {
    const uint8_t* in;
    size_t size;
    size_t pos;
    bool ok;
} fes_reader_t;

/* Returns NULL if fewer than `size` bytes are left. */
const uint8_t* fes_get_span(fes_reader_t* r, size_t size);
void fes_get_bytes(fes_reader_t* r, void* out, size_t size);
uint8_t fes_get_u8(fes_reader_t* r);
/* Also fails if the value is above `max`. */
uint8_t fes_get_u8_max(fes_reader_t* r, uint8_t max);
bool fes_get_bool(fes_reader_t* r);
uint16_t fes_get_u16(fes_reader_t* r);
uint32_t fes_get_u32(fes_reader_t* r);
uint64_t fes_get_u64(fes_reader_t* r);
void fes_require(fes_reader_t* r, bool condition);

/* ---- Cartridge images (cart.c) ---- */

typedef struct fes_error {
    char text[256];
} fes_error_t;

#if defined(__GNUC__) || defined(__clang__)
#  define FES_PRINTF(format_index, first_arg) \
      __attribute__((format(printf, format_index, first_arg)))
#else
#  define FES_PRINTF(format_index, first_arg)
#endif

/* Formats a message and returns `status`. `error` may be NULL. */
fes_status_t fes_error_set(fes_error_t* error, fes_status_t status, const char* format, ...)
    FES_PRINTF(3, 4);

typedef struct fes_cart_image {
    const uint8_t* wasm; /* Points into the parsed data. */
    size_t wasm_size;
    fes_cart_info_t info;
    /* Largest declared table, in elements. */
    uint32_t table_max_elements;
} fes_cart_image_t;

fes_status_t fes_cart_parse(
    const uint8_t* data,
    size_t size,
    fes_cart_image_t* out,
    fes_error_t* error
);

/* ---- WebAssembly VM (vm_wamr.c, vm_bindings.c) ---- */

/* What the cartridge is running for. Bindings are limited to some of these. */
typedef enum fes_phase {
    FES_PHASE_IDLE = 0,
    FES_PHASE_BOOT = 1,
    FES_PHASE_UPDATE = 2,
    FES_PHASE_RASTER = 3, /* fes_on_scanline(), fes_on_sprite0_hit() */
    FES_PHASE_AUDIO = 4   /* fes_on_dmc_finish() */
} fes_phase_t;

#define FES_IN(phase) (1U << (unsigned)(phase))
#define FES_IN_MAIN (FES_IN(FES_PHASE_BOOT) | FES_IN(FES_PHASE_UPDATE))
#define FES_IN_ANY (FES_IN_MAIN | FES_IN(FES_PHASE_RASTER) | FES_IN(FES_PHASE_AUDIO))

/* Host functions take up to 6 i32 arguments. */
#define FES_VM_MAX_ARGS 6U

typedef int64_t (*fes_vm_host_fn)(fes_console_t* console, const int32_t* args);

typedef struct fes_vm_binding {
    const char* name;
    const char* signature; /* "(iii)i": i = i32, I = i64, no result = void */
    uint32_t phases;       /* FES_IN() set. Elsewhere the call returns FES_ERR_BAD_CONTEXT. */
    fes_vm_host_fn fn;
} fes_vm_binding_t;

extern const fes_vm_binding_t fes_vm_bindings[];
extern const size_t fes_vm_binding_count;

typedef enum fes_vm_entry {
    FES_VM_ENTRY_INIT = 0,
    FES_VM_ENTRY_UPDATE,
    FES_VM_ENTRY_ON_SPRITE0_HIT,
    FES_VM_ENTRY_ON_SCANLINE,
    FES_VM_ENTRY_ON_DMC_FINISH,
    FES_VM_ENTRY_COUNT
} fes_vm_entry_t;

typedef struct fes_vm fes_vm_t;

typedef struct fes_vm_info {
    uint32_t pages;
    uint32_t max_pages;
    uint32_t globals_bytes;
} fes_vm_info_t;

/* Loads and instantiates a module without running any of its code. Copies the binary. */
fes_status_t fes_vm_create(
    fes_console_t* console,
    const fes_cart_image_t* image,
    bool dev_mode,
    fes_vm_t** out,
    fes_error_t* error
);
void fes_vm_destroy(fes_vm_t* vm);

/* Replaces the instance with a fresh one. On failure the old one remains. */
fes_status_t fes_vm_reinstantiate(fes_vm_t* vm, fes_error_t* error);

/*
 * Runs the start section, _initialize or __wasm_call_ctors, and fes_init(). Can only fail with
 * FES_ERR_TRAP. `instruction_limit` is per call; a negative value means unlimited.
 */
fes_status_t fes_vm_boot(fes_vm_t* vm, int32_t instruction_limit, fes_error_t* error);
bool fes_vm_has(const fes_vm_t* vm, fes_vm_entry_t entry);
fes_status_t fes_vm_call(
    fes_vm_t* vm,
    fes_vm_entry_t entry,
    const int32_t* args,
    uint32_t arg_count,
    int32_t instruction_limit,
    fes_error_t* error
);

/*
 * Returns the host address of `len` bytes at `ptr`, both taken as unsigned, or NULL if they are not
 * entirely inside linear memory. Valid until the cartridge runs again.
 */
uint8_t* fes_vm_span(const fes_vm_t* vm, int32_t ptr, int32_t len);

/* Makes the running cartridge trap as soon as the current host function returns. */
void fes_vm_trap(fes_vm_t* vm, const char* message);

void fes_vm_get_info(const fes_vm_t* vm, fes_vm_info_t* out);

/*
 * Returns false, having written nothing, if the globals and tables are larger than max_aux.
 */
bool fes_vm_write_state(const fes_vm_t* vm, fes_writer_t* w, uint32_t max_aux);

/* A validated snapshot. It points into the reader's data. */
typedef struct fes_vm_snapshot {
    const uint8_t* aux;
    const uint8_t* memory;
    uint32_t memory_size;
    void* block; /* Preallocated linear memory if its size changes. */
} fes_vm_snapshot_t;

/* Validates and allocates, but leaves `vm` alone. Then either apply or discard the result. */
fes_status_t fes_vm_prepare_state(const fes_vm_t* vm, fes_reader_t* r, fes_vm_snapshot_t* out);
void fes_vm_apply_state(fes_vm_t* vm, fes_vm_snapshot_t* snapshot);
void fes_vm_discard_state(fes_vm_snapshot_t* snapshot);

/* ---- Video (video.c) ---- */

/* Bank limit in developer mode: 64 MiB of CHR data. */
#define FES_CHR_BANK_COUNT_DEV 65536U

/*
 * What MOJO-8 does not have. Everything else about the PPU (palettes, mask, status, nametables, OAM,
 * pattern tables, and so on) exists only in MOJO-8 and is read back with its getters.
 */
typedef struct fes_video_regs {
    uint16_t scroll_x; /* Where every frame starts. Splits change the scroll of MOJO-8 itself. */
    uint16_t scroll_y;
    uint32_t chr_slots[FES_CHR_SLOT_COUNT];
    fes_debug_split_t splits[FES_RASTER_SPLIT_COUNT];
    uint8_t watched_lines[FES_SCREEN_HEIGHT / 8U]; /* Bit set, one bit per scanline. */
    bool watch_sprite0;
} fes_video_regs_t;

/*
 * The 2bpp bank pool exists only here. The pattern tables of MOJO-8 always hold the unpacked tiles of
 * the mapped banks.
 */
typedef struct fes_video {
    fes_video_regs_t regs;
    uint8_t* chr;
    uint32_t chr_bank_count;
    /* What callbacks see: MOJO-8 clears its flags when the picture starts. Not part of a state. */
    uint8_t previous_status;
} fes_video_t;

bool fes_video_init(fes_console_t* console);
void fes_video_free(fes_console_t* console);
/* Expects a freshly reset MOJO-8 context. */
fes_status_t fes_video_reset(fes_console_t* console);

fes_status_t fes_video_render(fes_console_t* console);
void fes_video_on_scanline(mojo8_context_t* ctx, uint16_t scanline, void* user_data);
void fes_video_on_sprite0_hit(mojo8_context_t* ctx, uint16_t x, uint16_t y, void* user_data);

fes_status_t fes_video_set_backdrop(fes_console_t* console, int32_t color);
fes_status_t fes_video_set_palette(
    fes_console_t* console,
    bool obj,
    int32_t palette,
    const int32_t colors[3]
);
fes_status_t fes_video_set_mask(fes_console_t* console, int32_t flags);
/* FES_VIDEO_STATUS_* as latched by MOJO-8. In a callback, that is the frame in progress. */
uint8_t fes_video_live_status(const fes_console_t* console);
/* FES_VIDEO_STATUS_* of the previous frame, for the cartridge. The same during a whole frame. */
uint8_t fes_video_get_status(const fes_console_t* console);
fes_status_t fes_video_load_chr(
    fes_console_t* console,
    int32_t bank,
    const uint8_t* data,
    size_t size,
    bool indexed
);
fes_status_t fes_video_set_chr_tile(
    fes_console_t* console,
    int32_t bank,
    int32_t tile,
    const uint8_t* data,
    size_t size
);
fes_status_t fes_video_map_chr(
    fes_console_t* console,
    uint32_t first_slot,
    uint32_t slot_count,
    int32_t first_bank
);
fes_status_t fes_video_set_bg_table(fes_console_t* console, int32_t table);
fes_status_t fes_video_set_obj_table(fes_console_t* console, int32_t table);
fes_status_t fes_video_set_mirroring(fes_console_t* console, int32_t mode);
fes_status_t fes_video_set_scroll(fes_console_t* console, int32_t x, int32_t y);
fes_status_t fes_video_set_tile(
    fes_console_t* console,
    int32_t nametable,
    int32_t x,
    int32_t y,
    int32_t tile
);
fes_status_t fes_video_set_attribute(
    fes_console_t* console,
    int32_t nametable,
    int32_t x,
    int32_t y,
    int32_t palette
);
fes_status_t fes_video_write_tiles(fes_console_t* console, int32_t nametable, const uint8_t* tiles);
fes_status_t fes_video_write_attributes(
    fes_console_t* console,
    int32_t nametable,
    const uint8_t* palettes
);
fes_status_t fes_video_clear_nametable(
    fes_console_t* console,
    int32_t nametable,
    int32_t tile,
    int32_t palette
);
fes_status_t fes_video_set_sprite_mode(fes_console_t* console, int32_t mode);
fes_status_t fes_video_set_sprite(
    fes_console_t* console,
    int32_t index,
    int32_t x,
    int32_t y,
    int32_t tile,
    int32_t palette,
    int32_t flags
);
fes_status_t fes_video_hide_sprite(fes_console_t* console, int32_t index);
fes_status_t fes_video_clear_sprites(fes_console_t* console);
void fes_video_clear_raster(fes_console_t* console);
fes_status_t fes_video_set_split(
    fes_console_t* console,
    int32_t slot,
    int32_t scanline,
    int32_t scroll_x,
    int32_t scroll_y
);
fes_status_t fes_video_watch_scanline(fes_console_t* console, int32_t scanline, bool enable);
fes_status_t fes_video_watch_sprite0(fes_console_t* console, bool enable);

/* A validated snapshot. `chr` points into the reader's data. */
typedef struct fes_video_snapshot {
    fes_video_regs_t regs;
    const uint8_t* chr;
    uint32_t chr_bank_count;
    uint8_t* block; /* Preallocated bank pool if its size changes. */
} fes_video_snapshot_t;

void fes_video_write_state(const fes_video_t* video, fes_writer_t* w);
void fes_video_read_state(fes_reader_t* r, bool dev_mode, fes_video_snapshot_t* out);
/*
 * Allocates what applying the snapshot needs, but leaves `video` alone. Returns false if out of
 * memory. Then either apply or discard the snapshot.
 */
bool fes_video_prepare_state(const fes_video_t* video, fes_video_snapshot_t* snapshot);
/*
 * Cannot fail. MOJO-8 must have loaded its own state already. Its base scroll and pattern tables
 * follow the snapshot, whatever that state contained.
 */
void fes_video_apply_state(fes_console_t* console, fes_video_snapshot_t* snapshot);
void fes_video_discard_state(fes_video_snapshot_t* snapshot);

/* ---- Sound banks (assets.c) ---- */

/*
 * Finds the stream of `channel` in entry `id` of a validated bank. Returns false if the entry does
 * not use the channel.
 */
bool fes_sound_find_stream(
    const uint8_t* bank,
    uint32_t id,
    uint32_t channel,
    uint32_t* out_offset
);
/*
 * Whether a command of the validated stream at `start` begins at `pos`. Unless `loop_pos` is NULL,
 * it must also be the position after one of the stream's LOOP commands.
 */
bool fes_sound_has_command_at(
    const uint8_t* bank,
    uint32_t start,
    uint32_t pos,
    const uint32_t* loop_pos
);

/* ---- Audio (audio.c) ---- */

#define FES_SFX_VOICE_COUNT 8U

/* Channel registers in the packed form of the cartridge API (sdk/c/fes.h). */
typedef struct fes_apu_regs {
    bool enabled;
    uint16_t period;
    uint8_t duty;
    uint8_t vol_env;
    uint8_t sweep;
    uint16_t linear;
    uint16_t length;
    uint16_t dmc_offset;
    uint16_t dmc_length;
    uint8_t dmc_flags;
} fes_apu_regs_t;

/* One stream of a sound bank being played. */
typedef struct fes_stream {
    bool active;
    bool sounding;  /* A note is on. */
    bool retrigger; /* The note has not been started on the hardware yet. */
    bool dirty;     /* The hardware does not have the current values yet. */
    bool has_loop;
    uint8_t note_length;
    uint8_t vol_env;
    uint8_t duty; /* Noise: 1 in short mode. */
    uint8_t sweep;      /* Of the sounding note. */
    uint8_t next_sweep; /* Set by SWEEP; replaces `sweep` at the next NOTE or PERIOD. */
    uint8_t sample_offset;
    uint8_t sample_length;
    uint8_t wait;
    uint16_t period;
    uint32_t start;
    uint32_t pos;
    uint32_t loop_pos;
} fes_stream_t;

typedef struct fes_player {
    bool active;
    bool loop;
    uint8_t priority;
    uint16_t id;
    uint32_t serial; /* Start order, to break priority ties. */
    fes_stream_t streams[FES_APU_CHANNEL_COUNT];
} fes_player_t;

typedef struct fes_sound_bank {
    uint32_t size; /* 0 when none is loaded. */
    uint32_t count;
    uint8_t data[FES_SOUND_BANK_MAX_BYTES];
} fes_sound_bank_t;

typedef struct fes_channel {
    uint8_t owner;          /* fes_apu_owner_t that the hardware currently plays. */
    uint32_t owner_serial;  /* Serial of that sound effect or song. */
    bool direct;            /* Claimed by the low-level API. */
    fes_apu_regs_t regs;
} fes_channel_t;

/* The sound driver. Everything but `mojo` belongs to the save state. */
typedef struct fes_audio {
    mojo8_context_t* mojo; /* The APU it plays on. Not owned. */
    fes_channel_t channels[FES_APU_CHANNEL_COUNT];
    fes_player_t sfx[FES_SFX_VOICE_COUNT];
    fes_player_t bgm;
    bool bgm_paused;
    uint32_t next_serial;
    uint8_t dmc_memory[FES_DMC_MEMORY_BYTES];
    fes_sound_bank_t banks[2]; /* Indexed by fes_sound_kind_t. */
} fes_audio_t;

/* Keeps `mojo`. */
void fes_audio_reset(fes_audio_t* audio);
/* Runs the sound driver for one frame. */
void fes_audio_tick(fes_audio_t* audio);
void fes_audio_on_dmc_finish(mojo8_context_t* ctx, uint8_t channel, void* user_data);

fes_status_t fes_audio_load_bank(
    fes_audio_t* audio,
    fes_sound_kind_t kind,
    const uint8_t* data,
    size_t size
);
fes_status_t fes_audio_play_sfx(fes_audio_t* audio, int32_t id, int32_t priority);
fes_status_t fes_audio_stop_sfx(fes_audio_t* audio, int32_t id);
fes_status_t fes_audio_play_bgm(fes_audio_t* audio, int32_t id, bool loop);
void fes_audio_stop_bgm(fes_audio_t* audio);
void fes_audio_pause_bgm(fes_audio_t* audio, bool paused);

fes_status_t fes_audio_direct_pulse(fes_audio_t* audio, const int32_t args[6]);
fes_status_t fes_audio_direct_triangle(fes_audio_t* audio, const int32_t args[3]);
fes_status_t fes_audio_direct_noise(fes_audio_t* audio, const int32_t args[4]);
fes_status_t fes_audio_direct_dmc(fes_audio_t* audio, const int32_t args[4]);
fes_status_t fes_audio_stop_dmc(fes_audio_t* audio);
fes_status_t fes_audio_set_dmc_level(fes_audio_t* audio, int32_t level);
fes_status_t fes_audio_write_dmc(
    fes_audio_t* audio,
    int32_t offset,
    const uint8_t* data,
    size_t size
);
fes_status_t fes_audio_release(fes_audio_t* audio, int32_t channel);

void fes_audio_write_state(const fes_audio_t* audio, fes_writer_t* w);
void fes_audio_read_state(fes_reader_t* r, fes_audio_t* out);

/* ---- Sound preview (preview.c) ---- */

struct fes_sound_preview {
    mojo8_context_t* mojo; /* Audio-only. */
    fes_audio_t audio;
};

/* ---- Save data (save.c) ---- */

/* Limit in developer mode: fes_save_get_size() reports the size as an i32. */
#define FES_SAVE_MAX_BYTES_DEV ((size_t)INT32_MAX)

typedef struct fes_save {
    uint8_t* data;
    size_t size;
    size_t capacity;  /* At least FES_SAVE_AUTO_BYTES. */
    size_t confirmed; /* Largest size the host has approved. */
    bool denied;      /* The host has refused a request, so it is not asked again. */
    bool dirty;
    bool commit_requested;
} fes_save_t;

bool fes_save_init(fes_save_t* save);
void fes_save_free(fes_save_t* save);
/* Empties the save data for a new cartridge. */
void fes_save_clear(fes_save_t* save);

/* Save data for the next cartridge, allocated while the current one is still in place. */
typedef struct fes_save_stage {
    uint8_t* block; /* `size` bytes, or NULL if the existing buffer is large enough. */
    size_t size;
    bool has_data; /* A copy of the host's save file; else a request of the metadata. */
} fes_save_stage_t;

/*
 * `size` bytes at `data` win over the `save_bytes` of the metadata. Fails without changing anything
 * if the data is too large or memory runs out. Then either start with or discard the result.
 */
fes_status_t fes_save_prepare(
    const fes_save_t* save,
    bool dev_mode,
    const void* data,
    size_t size,
    uint32_t save_bytes,
    fes_save_stage_t* out,
    fes_error_t* error
);
/*
 * Fills the cleared save data of a new cartridge. Cannot fail: if the size policy or the host
 * refuses what the metadata asks for, the cartridge simply starts without save data.
 */
void fes_save_start(fes_console_t* console, fes_save_stage_t* stage);
void fes_save_discard(fes_save_stage_t* stage);

fes_status_t fes_save_grow(fes_console_t* console, uint64_t size);
fes_status_t fes_save_write(
    fes_console_t* console,
    int32_t offset,
    const uint8_t* data,
    size_t size
);

/* ---- Save states (state.c) ---- */

typedef struct fes_state_sizes {
    uint64_t core;
    uint64_t mojo;
    uint64_t vm;
} fes_state_sizes_t;

/* Size of a state with these sections and its header. Returns false if it exceeds `max`. */
bool fes_state_total(const fes_state_sizes_t* sizes, uint64_t max, uint64_t* out);

/* fes_state_size() and fes_state_save() with explicit total and VM auxiliary size limits. */
size_t fes_state_size_within(const fes_console_t* console, size_t max_total, uint32_t max_aux);
fes_status_t fes_state_save_within(
    fes_console_t* console,
    void* out,
    size_t size,
    size_t* out_written,
    size_t max_total,
    uint32_t max_aux
);

/* ---- Console (core.c, debug.c) ---- */

struct fes_console {
    fes_config_t config;
    bool dev_mode; /* Of the loaded cartridge. */
    fes_phase_t phase;
    bool faulted;
    fes_error_t error;

    mojo8_context_t* mojo;
    fes_vm_t* vm; /* NULL when no cartridge is loaded. */
    fes_cart_info_t cart;

    /* Serialized core state. */
    uint64_t frame_count;
    uint64_t prng;
    uint8_t held[FES_PLAYER_COUNT];
    uint8_t pressed[FES_PLAYER_COUNT];
    uint8_t released[FES_PLAYER_COUNT];

    fes_video_t video;
    fes_audio_t audio;
    fes_save_t save;

    uint8_t next_input[FES_PLAYER_COUNT];

    /* Work that host functions did for the cartridge in this frame. See fes_console_charge(). */
    uint64_t host_work;
    uint32_t dmc_callbacks;

    uint8_t framebuffer[FES_SCREEN_WIDTH * FES_SCREEN_HEIGHT];
    int16_t pcm[FES_AUDIO_FRAMES_PER_STEP * FES_AUDIO_OUTPUT_CHANNELS];
    int16_t pcm_history[FES_DEBUG_PCM_HISTORY_FRAMES * FES_AUDIO_OUTPUT_CHANNELS];
    size_t pcm_history_pos;
    size_t pcm_history_count;

    fes_debug_log_entry_t log[FES_DEBUG_LOG_ENTRIES];
    uint64_t log_total;
};

/*
 * The instruction budget does not see how long host functions take. This traps a cartridge whose
 * host calls move more than a generous number of bytes in one frame.
 */
void fes_console_charge(fes_console_t* console, size_t bytes);

/* Calls a callback export during rendering. Marks the console as faulted if it traps. */
void fes_console_call_callback(
    fes_console_t* console,
    fes_vm_entry_t entry,
    const int32_t* args,
    uint32_t arg_count
);

/* -1 if unlimited. */
int32_t fes_console_frame_limit(const fes_console_t* console);

/*
 * The check at the start of every host function that changes or snapshots the console. Fails with
 * FES_ERR_INVALID_ARG if `console` is NULL, and with FES_ERR_BAD_CONTEXT inside a host callback.
 */
fes_status_t fes_console_enter(const fes_console_t* console);

/* Sets the console's error text and returns `status`. */
fes_status_t fes_console_fail(fes_console_t* console, fes_status_t status, const char* message);

uint32_t fes_console_random(fes_console_t* console);
void fes_console_seed_random(fes_console_t* console, uint32_t seed);

void fes_console_log(fes_console_t* console, bool from_console, const uint8_t* text, size_t size);
void fes_console_push_pcm_history(fes_console_t* console);

fes_status_t fes_status_from_mojo8(mojo8_status_t status);

/*
 * The virtual hardware of docs/spec.md section 2. Without a console, it is only the APU: MOJO-8 then
 * allocates no VRAM, and there are no callbacks.
 */
mojo8_config_t fes_mojo8_config(fes_console_t* console);

#endif /* FES_INTERNAL_H */
