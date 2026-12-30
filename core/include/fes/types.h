#ifndef FES_TYPES_H
#define FES_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FES_VERSION_MAJOR 0
#define FES_VERSION_MINOR 1
#define FES_VERSION_PATCH 0

/* ---- Virtual hardware constants (docs/spec.md section 2) ---- */

#define FES_SCREEN_WIDTH 256U
#define FES_SCREEN_HEIGHT 240U
#define FES_FRAME_RATE 60U
#define FES_PLAYER_COUNT 2U

#define FES_PALETTE_SIZE 64U
#define FES_SUBPALETTE_COUNT 4U
#define FES_SUBPALETTE_COLORS 4U

#define FES_PATTERN_TABLE_COUNT 2U
#define FES_PATTERN_TABLE_TILES 256U
#define FES_TILE_BYTES 16U         /* 2bpp: 8 bytes of plane 0, then 8 bytes of plane 1. */
#define FES_TILE_PIXELS 64U        /* 8 x 8, one byte per pixel when unpacked. */
#define FES_CHR_BANK_TILES 64U
#define FES_CHR_BANK_BYTES 1024U
#define FES_CHR_BANK_COUNT 256U    /* Bank pool size outside developer mode. */
#define FES_CHR_SLOT_COUNT 8U

#define FES_NAMETABLE_COUNT 2U
#define FES_NAMETABLE_COLS 32U
#define FES_NAMETABLE_ROWS 30U
#define FES_NAMETABLE_TILES 960U
#define FES_ATTRIBUTE_COLS 16U
#define FES_ATTRIBUTE_ROWS 15U
#define FES_ATTRIBUTE_BLOCKS 240U

#define FES_SPRITE_COUNT 64U
#define FES_RASTER_SPLIT_COUNT 8U

#define FES_AUDIO_SAMPLE_RATE 44100U
#define FES_AUDIO_CLOCK_HZ 1789773U
#define FES_AUDIO_OUTPUT_CHANNELS 2U
#define FES_AUDIO_FRAMES_PER_STEP 735U /* 44100 / 60 */
#define FES_APU_CHANNEL_COUNT 5U
#define FES_DMC_MEMORY_BYTES 4096U

#define FES_WASM_PAGE_BYTES 65536U
#define FES_WASM_MAX_PAGES 32U /* Linear memory limit outside developer mode: 2 MiB. */

#define FES_SAVE_AUTO_BYTES 65536U       /* Granted without asking. */
#define FES_SAVE_CONFIRM_BYTES 1048576U  /* Granted after on_save_resize_request; the hard limit. */

/* Controller bits, as used by fes_set_input(). */
#define FES_BTN_A 0x01U
#define FES_BTN_B 0x02U
#define FES_BTN_SELECT 0x04U
#define FES_BTN_START 0x08U
#define FES_BTN_UP 0x10U
#define FES_BTN_DOWN 0x20U
#define FES_BTN_LEFT 0x40U
#define FES_BTN_RIGHT 0x80U

/*
 * Status codes, shared by this library and the cartridge API. The values are part of the cartridge
 * ABI: sdk/c/fes.h defines the same numbers.
 */
typedef enum fes_status {
    FES_OK = 0,
    FES_ERR_INVALID_ARG = -1,       /* NULL pointer, wrong length, or unknown mode / flag. */
    FES_ERR_OUT_OF_RANGE = -2,      /* Index, coordinate, or value outside its range. */
    FES_ERR_FAULT = -3,             /* (ptr, len) is not inside the cartridge's linear memory. */
    FES_ERR_LIMIT = -4,             /* A size or resource limit would be exceeded. */
    FES_ERR_DENIED = -5,            /* The user or host refused the request. */
    FES_ERR_BAD_CONTEXT = -6,       /* Not allowed now, e.g. inside a callback. */
    FES_ERR_OUT_OF_MEMORY = -7,
    FES_ERR_BAD_FORMAT = -8,        /* Malformed cartridge, sound bank, or state. */
    FES_ERR_UNSUPPORTED = -9,       /* Well-formed, but a version or feature FES does not have. */
    FES_ERR_NO_CARTRIDGE = -10,
    FES_ERR_TRAP = -11,             /* The cartridge crashed or ran out of its frame budget. */
    FES_ERR_BUFFER_TOO_SMALL = -12,
    FES_ERR_MISMATCH = -13,         /* The state belongs to a different cartridge. */
    FES_ERR_INTERNAL = -14
} fes_status_t;

/* Returns a static English description. Never NULL. */
const char* fes_status_string(fes_status_t status);

/*
 * All callbacks run synchronously inside a fes_* call, and should not call back into the same
 * console. Loading, resetting, stepping, saving and loading states, and fes_save_import() fail there
 * with FES_ERR_BAD_CONTEXT; fes_destroy() and fes_unload_cartridge() do nothing. This includes
 * the on_log call that reports a crash.
 */
typedef struct fes_host_callbacks {
    /*
     * The cartridge wants more than FES_SAVE_AUTO_BYTES of save data. Returns true to allow
     * `requested_bytes`. After a refusal it is not called again until a cartridge is loaded. NULL
     * refuses every such request.
     */
    bool (*on_save_resize_request)(size_t requested_bytes, size_t current_bytes, void* user_data);
    /* Optional. `utf8_msg` is valid UTF-8, `len` bytes long, and also null-terminated. */
    void (*on_log)(const char* utf8_msg, size_t len, void* user_data);
    void* user_data;
} fes_host_callbacks_t;

/*
 * Runaway-loop guard. The budget is counted in executed WebAssembly instructions, not wall-clock
 * time, so that hosts with the same interpreter stop a cartridge at the same point. 1 ms stands for
 * this many instructions.
 */
#define FES_INSTRUCTIONS_PER_BUDGET_MS 100000U
#define FES_FRAME_BUDGET_DEFAULT_MS 200U
#define FES_FRAME_BUDGET_MAX_MS 20000U
#define FES_FRAME_BUDGET_UNLIMITED UINT32_MAX /* Developer mode only; otherwise the maximum. */

typedef struct fes_config {
    /*
     * Raises the limits: 65535 pages of memory, 65536 CHR banks, and 2 GiB - 1 of save data. See
     * fes_set_dev_mode().
     */
    bool dev_mode;
    /* Budget of one fes_update() call. 0 selects the default (ten times that in developer mode). */
    uint32_t frame_budget_ms;
    fes_host_callbacks_t callbacks;
} fes_config_t;

typedef struct fes_console fes_console_t;

typedef enum fes_cart_format {
    FES_CART_FORMAT_NONE = 0,
    FES_CART_FORMAT_WASM = 1, /* .wasm or .fes */
    FES_CART_FORMAT_PNG = 2   /* .fes.png */
} fes_cart_format_t;

#define FES_CART_ID_MAX 64U
#define FES_NO_MEMORY_LIMIT UINT32_MAX

/* Strings are null-terminated UTF-8; overlong metadata is cut at a character boundary. */
typedef struct fes_cart_info {
    fes_cart_format_t format;
    size_t wasm_size;
    uint8_t sha256[32]; /* Of the WebAssembly binary. */
    /* Identifies save data: `id` if valid, else the first 16 bytes of `sha256` in hex. */
    char key[FES_CART_ID_MAX + 1U];

    /* From the fes.meta custom section. Empty or 0 when missing. */
    bool has_meta;
    char id[FES_CART_ID_MAX + 1U];
    char title[128];
    char author[128];
    char version[32];
    uint32_t save_bytes;

    uint32_t memory_min_pages;
    uint32_t memory_max_pages; /* FES_NO_MEMORY_LIMIT if undeclared. */
} fes_cart_info_t;

#ifdef __cplusplus
}
#endif

#endif /* FES_TYPES_H */
