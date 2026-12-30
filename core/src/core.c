#include "internal.h"

#include <stdlib.h>

/* Boot code may unpack assets, so it gets several frames' worth of instructions per call. */
#define FES_BOOT_BUDGET_FACTOR 10
/* Each render callback gets this fraction of a frame's budget. */
#define FES_CALLBACK_BUDGET_DIVISOR 100
/* Data that host functions process per frame before the cartridge is considered runaway. */
#define FES_HOST_WORK_LIMIT (UINT64_C(64) * 1024U * 1024U)
/* A DMC sample of one byte at the fastest NES rate ends about 69 times per frame. */
#define FES_DMC_CALLBACK_LIMIT 256U

const char* fes_status_string(fes_status_t status) {
    switch (status) {
    case FES_OK:
        return "ok";
    case FES_ERR_INVALID_ARG:
        return "invalid argument";
    case FES_ERR_OUT_OF_RANGE:
        return "value out of range";
    case FES_ERR_FAULT:
        return "pointer outside linear memory";
    case FES_ERR_LIMIT:
        return "limit exceeded";
    case FES_ERR_DENIED:
        return "request denied";
    case FES_ERR_BAD_CONTEXT:
        return "not allowed in this context";
    case FES_ERR_OUT_OF_MEMORY:
        return "out of memory";
    case FES_ERR_BAD_FORMAT:
        return "malformed data";
    case FES_ERR_UNSUPPORTED:
        return "unsupported feature or version";
    case FES_ERR_NO_CARTRIDGE:
        return "no cartridge loaded";
    case FES_ERR_TRAP:
        return "cartridge crashed";
    case FES_ERR_BUFFER_TOO_SMALL:
        return "buffer too small";
    case FES_ERR_MISMATCH:
        return "state belongs to another cartridge";
    case FES_ERR_INTERNAL:
        return "internal error";
    default:
        return "unknown status";
    }
}

fes_status_t fes_status_from_mojo8(mojo8_status_t status) {
    switch (status) {
    case MOJO8_OK:
        return FES_OK;
    case MOJO8_ERR_INVALID_ARG:
        return FES_ERR_INVALID_ARG;
    case MOJO8_ERR_OUT_OF_RANGE:
        return FES_ERR_OUT_OF_RANGE;
    case MOJO8_ERR_OUT_OF_MEMORY:
        return FES_ERR_OUT_OF_MEMORY;
    case MOJO8_ERR_BUFFER_TOO_SMALL:
        return FES_ERR_BUFFER_TOO_SMALL;
    case MOJO8_ERR_INVALID_STATE:
        return FES_ERR_BAD_FORMAT;
    case MOJO8_ERR_UNSUPPORTED_VERSION:
        return FES_ERR_UNSUPPORTED;
    case MOJO8_ERR_CONFIG_MISMATCH:
        return FES_ERR_MISMATCH;
    default:
        return FES_ERR_INTERNAL;
    }
}

fes_status_t fes_console_fail(fes_console_t* console, fes_status_t status, const char* message) {
    return fes_error_set(&console->error, status, "%s", message);
}

/* ---- Random numbers: PCG32 (XSH-RR) ---- */

uint32_t fes_console_random(fes_console_t* console) {
    const uint64_t old = console->prng;
    console->prng = old * UINT64_C(6364136223846793005) + UINT64_C(1442695040888963407);
    const uint32_t shifted = (uint32_t)(((old >> 18U) ^ old) >> 27U);
    const uint32_t rotation = (uint32_t)(old >> 59U);
    return (shifted >> rotation) | (shifted << ((32U - rotation) & 31U));
}

void fes_console_seed_random(fes_console_t* console, uint32_t seed) {
    console->prng = 0U;
    (void)fes_console_random(console);
    console->prng += seed;
    (void)fes_console_random(console);
}

fes_status_t fes_console_enter(const fes_console_t* console) {
    if (console == NULL) {
        return FES_ERR_INVALID_ARG;
    }
    return console->phase == FES_PHASE_IDLE ? FES_OK : FES_ERR_BAD_CONTEXT;
}

/* ---- Budgets and callbacks ---- */

static int32_t fes_clamp_limit(uint64_t instructions) {
    return instructions > INT32_MAX ? INT32_MAX : (int32_t)instructions;
}

int32_t fes_console_frame_limit(const fes_console_t* console) {
    uint32_t ms = console->config.frame_budget_ms;
    if (ms == FES_FRAME_BUDGET_UNLIMITED && console->dev_mode) {
        return -1;
    }
    if (ms == 0U) {
        ms = FES_FRAME_BUDGET_DEFAULT_MS * (console->dev_mode ? 10U : 1U);
    }
    ms = ms > FES_FRAME_BUDGET_MAX_MS ? FES_FRAME_BUDGET_MAX_MS : ms;
    return fes_clamp_limit((uint64_t)ms * FES_INSTRUCTIONS_PER_BUDGET_MS);
}

void fes_console_charge(fes_console_t* console, size_t bytes) {
    if (console->phase == FES_PHASE_IDLE || fes_console_frame_limit(console) < 0) {
        return;
    }
    console->host_work += bytes;
    if (console->host_work > FES_HOST_WORK_LIMIT && console->vm != NULL) {
        fes_vm_trap(console->vm, "host work limit exceeded");
    }
}

/* Calls the host's on_log, so `phase` must still say that the console is busy. */
static void fes_set_faulted(fes_console_t* console) {
    console->faulted = true;
    fes_console_log(
        console, true, (const uint8_t*)console->error.text, strlen(console->error.text)
    );
}

void fes_console_call_callback(
    fes_console_t* console,
    fes_vm_entry_t entry,
    const int32_t* args,
    uint32_t arg_count
) {
    if (console->faulted || !fes_vm_has(console->vm, entry)) {
        return;
    }
    if (entry == FES_VM_ENTRY_ON_DMC_FINISH &&
        ++console->dmc_callbacks > FES_DMC_CALLBACK_LIMIT) {
        (void)fes_console_fail(
            console, FES_ERR_TRAP, "fes_on_dmc_finish: too many samples in one frame"
        );
        fes_set_faulted(console);
        return;
    }
    int32_t limit = fes_console_frame_limit(console);
    if (limit > 0) {
        limit /= FES_CALLBACK_BUDGET_DIVISOR; /* At least 1000: the smallest budget is 1 ms. */
    }
    if (fes_vm_call(console->vm, entry, args, arg_count, limit, &console->error) != FES_OK) {
        fes_set_faulted(console);
    }
}

/* ---- Creation ---- */

mojo8_config_t fes_mojo8_config(fes_console_t* console) {
    mojo8_config_t config = {
        .video = {
            .width = FES_SCREEN_WIDTH,
            .height = FES_SCREEN_HEIGHT,
            .tile_width = 8U,
            .tile_height = 8U,
            .attribute_cell_width = 16U,
            .attribute_cell_height = 16U,
            .palette_size = FES_PALETTE_SIZE,
            .bg_palette_count = FES_SUBPALETTE_COUNT,
            .obj_palette_count = FES_SUBPALETTE_COUNT,
            .colors_per_palette = FES_SUBPALETTE_COLORS,
            .pattern_table_count = FES_PATTERN_TABLE_COUNT,
            .tiles_per_pattern_table = FES_PATTERN_TABLE_TILES,
            .nametable_count = FES_NAMETABLE_COUNT,
            .max_sprites = FES_SPRITE_COUNT,
            .max_sprites_per_scanline = 8U,
            .on_scanline = fes_video_on_scanline,
            .on_sprite0_hit = fes_video_on_sprite0_hit,
            .callback_user_data = console,
        },
        .audio = {
            .sample_rate = FES_AUDIO_SAMPLE_RATE,
            .clock_hz = FES_AUDIO_CLOCK_HZ,
            .output_channels = FES_AUDIO_OUTPUT_CHANNELS,
            .pulse_channels = 2U,
            .triangle_channels = 1U,
            .noise_channels = 1U,
            .dmc_channels = 1U,
            .dmc_memory_bytes = FES_DMC_MEMORY_BYTES,
            .mixer = MOJO8_AUDIO_MIXER_NES_NONLINEAR,
            .frame_seq_mode = MOJO8_AUDIO_FRAME_SEQ_4_STEP,
            .enable_filter = true,
            .on_dmc_finish = console != NULL ? fes_audio_on_dmc_finish : NULL,
            .callback_user_data = console,
        },
    };
    if (console == NULL) {
        memset(&config.video, 0, sizeof(config.video)); /* Audio-only. */
    }
    return config;
}

/* Returns everything but the VM, the save data, and the log to its power-on state. */
static fes_status_t fes_power_on(fes_console_t* console) {
    console->frame_count = 0U;
    memset(console->held, 0, sizeof(console->held));
    memset(console->pressed, 0, sizeof(console->pressed));
    memset(console->released, 0, sizeof(console->released));
    fes_console_seed_random(console, 0U);
    console->faulted = false;
    console->host_work = 0U;
    console->dmc_callbacks = 0U;
    memset(console->framebuffer, 0, sizeof(console->framebuffer));
    memset(console->pcm, 0, sizeof(console->pcm));
    console->pcm_history_pos = 0U;
    console->pcm_history_count = 0U;
    fes_audio_reset(&console->audio);
    const fes_status_t status = fes_status_from_mojo8(mojo8_reset(console->mojo));
    return status == FES_OK ? fes_video_reset(console) : status;
}

fes_status_t fes_create(const fes_config_t* config, fes_console_t** out_console) {
    if (out_console == NULL) {
        return FES_ERR_INVALID_ARG;
    }
    *out_console = NULL;
    fes_console_t* console = (fes_console_t*)calloc(1U, sizeof(*console));
    if (console == NULL) {
        return FES_ERR_OUT_OF_MEMORY;
    }
    if (config != NULL) {
        console->config = *config;
    }
    console->dev_mode = console->config.dev_mode;

    const mojo8_config_t mojo_config = fes_mojo8_config(console);
    fes_status_t status = fes_status_from_mojo8(mojo8_create(&mojo_config, &console->mojo));
    console->audio.mojo = console->mojo;
    if (status == FES_OK && (!fes_video_init(console) || !fes_save_init(&console->save))) {
        status = FES_ERR_OUT_OF_MEMORY;
    }
    if (status == FES_OK) {
        status = fes_power_on(console);
    }
    if (status != FES_OK) {
        fes_destroy(console);
        return status;
    }
    *out_console = console;
    return FES_OK;
}

void fes_destroy(fes_console_t* console) {
    if (fes_console_enter(console) != FES_OK) {
        return;
    }
    fes_vm_destroy(console->vm);
    fes_save_free(&console->save);
    fes_video_free(console);
    mojo8_destroy(console->mojo);
    free(console);
}

/* ---- Cartridge ---- */

/* Drops the cartridge and its save data. */
static void fes_eject(fes_console_t* console) {
    fes_vm_destroy(console->vm);
    console->vm = NULL;
    memset(&console->cart, 0, sizeof(console->cart));
    console->dev_mode = console->config.dev_mode;
    fes_save_clear(&console->save);
    (void)fes_power_on(console);
}

static fes_status_t fes_boot(fes_console_t* console) {
    int32_t limit = fes_console_frame_limit(console);
    if (limit > 0) {
        limit = fes_clamp_limit((uint64_t)limit * FES_BOOT_BUDGET_FACTOR);
    }
    console->phase = FES_PHASE_BOOT;
    const fes_status_t status = fes_vm_boot(console->vm, limit, &console->error);
    if (status != FES_OK) {
        fes_set_faulted(console);
    }
    console->phase = FES_PHASE_IDLE;
    return status;
}

fes_status_t fes_load_cartridge_with_save(
    fes_console_t* console,
    const void* data,
    size_t size,
    const void* save_data,
    size_t save_size
) {
    if (console == NULL || data == NULL || (save_data == NULL && save_size > 0U)) {
        return FES_ERR_INVALID_ARG;
    }
    fes_status_t status = fes_console_enter(console);
    if (status != FES_OK) {
        return status;
    }
    console->error.text[0] = '\0';

    /* Everything that can fail without running the cartridge happens first. */
    const bool dev_mode = console->config.dev_mode;
    fes_cart_image_t image;
    fes_save_stage_t save;
    fes_vm_t* vm = NULL;
    status = fes_cart_parse((const uint8_t*)data, size, &image, &console->error);
    if (status != FES_OK) {
        return status;
    }
    status = fes_save_prepare(
        &console->save, dev_mode, save_data, save_size, image.info.save_bytes, &save,
        &console->error
    );
    if (status != FES_OK) {
        return status;
    }
    status = fes_vm_create(console, &image, dev_mode, &vm, &console->error);
    if (status != FES_OK) {
        fes_save_discard(&save);
        return status;
    }

    /* The image is good: from here on the old cartridge is gone. */
    fes_eject(console);
    console->vm = vm;
    console->cart = image.info;
    console->phase = FES_PHASE_BOOT; /* The host may be asked about the size. */
    fes_save_start(console, &save);
    status = fes_boot(console);
    if (status != FES_OK) {
        fes_eject(console);
    }
    return status;
}

fes_status_t fes_load_cartridge(fes_console_t* console, const void* data, size_t size) {
    return fes_load_cartridge_with_save(console, data, size, NULL, 0U);
}

void fes_unload_cartridge(fes_console_t* console) {
    if (fes_console_enter(console) == FES_OK && console->vm != NULL) {
        fes_eject(console);
    }
}

const fes_cart_info_t* fes_get_cart_info(const fes_console_t* console) {
    return console == NULL || console->vm == NULL ? NULL : &console->cart;
}

/* Checks the preconditions of calls that need a cartridge. */
static fes_status_t fes_begin(fes_console_t* console) {
    const fes_status_t status = fes_console_enter(console);
    if (status != FES_OK) {
        return status;
    }
    if (console->vm == NULL) {
        return fes_console_fail(console, FES_ERR_NO_CARTRIDGE, "no cartridge loaded");
    }
    return FES_OK;
}

fes_status_t fes_reset(fes_console_t* console) {
    fes_status_t status = fes_begin(console);
    if (status != FES_OK) {
        return status;
    }
    console->error.text[0] = '\0';
    status = fes_vm_reinstantiate(console->vm, &console->error);
    if (status == FES_OK) {
        status = fes_power_on(console);
    }
    return status == FES_OK ? fes_boot(console) : status;
}

void fes_set_dev_mode(fes_console_t* console, bool dev_mode) {
    if (console != NULL) {
        console->config.dev_mode = dev_mode;
        if (console->vm == NULL) {
            console->dev_mode = dev_mode;
        }
    }
}

bool fes_is_dev_mode(const fes_console_t* console) {
    return console != NULL && console->dev_mode;
}

/* ---- Frame ---- */

fes_status_t fes_set_input(fes_console_t* console, uint32_t player, uint8_t buttons) {
    if (console == NULL) {
        return FES_ERR_INVALID_ARG;
    }
    if (player >= FES_PLAYER_COUNT) {
        return FES_ERR_OUT_OF_RANGE;
    }
    console->next_input[player] = buttons;
    return FES_OK;
}

static fes_status_t fes_run_frame(fes_console_t* console) {
    console->phase = FES_PHASE_UPDATE;
    fes_status_t status = fes_vm_call(
        console->vm,
        FES_VM_ENTRY_UPDATE,
        NULL,
        0U,
        fes_console_frame_limit(console),
        &console->error
    );
    if (status != FES_OK) {
        fes_set_faulted(console);
        return status;
    }
    fes_audio_tick(&console->audio);
    status = fes_status_from_mojo8(mojo8_step_frame(console->mojo));

    if (status == FES_OK) {
        console->phase = FES_PHASE_RASTER;
        status = fes_video_render(console);
    }
    if (status == FES_OK && !console->faulted) {
        console->phase = FES_PHASE_AUDIO;
        status = fes_status_from_mojo8(
            mojo8_audio_render(console->mojo, console->pcm, FES_AUDIO_FRAMES_PER_STEP)
        );
    }
    return console->faulted ? FES_ERR_TRAP : status;
}

fes_status_t fes_step_frame(fes_console_t* console) {
    fes_status_t status = fes_begin(console);
    if (status != FES_OK) {
        return status;
    }
    if (console->faulted) {
        return FES_ERR_TRAP; /* The error text still describes the crash. */
    }
    console->error.text[0] = '\0';
    console->host_work = 0U;
    console->dmc_callbacks = 0U;
    for (size_t i = 0U; i < FES_PLAYER_COUNT; ++i) {
        const uint8_t before = console->held[i];
        const uint8_t now = console->next_input[i];
        console->held[i] = now;
        console->pressed[i] = (uint8_t)(now & ~before);
        console->released[i] = (uint8_t)(before & ~now);
    }

    status = fes_run_frame(console);
    console->phase = FES_PHASE_IDLE;
    if (status != FES_OK) {
        memset(console->pcm, 0, sizeof(console->pcm));
        return status;
    }
    ++console->frame_count;
    fes_console_push_pcm_history(console);
    return FES_OK;
}

uint64_t fes_get_frame_count(const fes_console_t* console) {
    return console == NULL ? 0U : console->frame_count;
}

bool fes_is_faulted(const fes_console_t* console) {
    return console != NULL && console->faulted;
}

const char* fes_get_last_error(const fes_console_t* console) {
    return console == NULL ? "" : console->error.text;
}

/* ---- Output ---- */

const uint8_t* fes_get_framebuffer_indices(const fes_console_t* console) {
    return console == NULL ? NULL : console->framebuffer;
}

static fes_status_t fes_convert(
    const fes_console_t* console,
    void* out,
    size_t stride_bytes,
    bool rgba
) {
    if (console == NULL || out == NULL) {
        return FES_ERR_INVALID_ARG;
    }
    if (stride_bytes < FES_SCREEN_WIDTH * 4U) {
        return FES_ERR_BUFFER_TOO_SMALL;
    }
    for (size_t y = 0U; y < FES_SCREEN_HEIGHT; ++y) {
        uint8_t* row = (uint8_t*)out + y * stride_bytes;
        for (size_t x = 0U; x < FES_SCREEN_WIDTH; ++x) {
            const uint32_t rgb = fes_palette_rgb888[console->framebuffer[y * FES_SCREEN_WIDTH + x]];
            const uint8_t bytes[4] = {
                (uint8_t)(rgb >> 16U), (uint8_t)(rgb >> 8U), (uint8_t)rgb, 0xFFU
            };
            memcpy(row + 4U * x, rgba ? (const void*)bytes : (const void*)&rgb, 4U);
        }
    }
    return FES_OK;
}

fes_status_t fes_convert_rgba8888(const fes_console_t* console, void* out, size_t stride_bytes) {
    return fes_convert(console, out, stride_bytes, true);
}

fes_status_t fes_convert_xrgb8888(const fes_console_t* console, void* out, size_t stride_bytes) {
    return fes_convert(console, out, stride_bytes, false);
}

const int16_t* fes_get_audio_pcm(const fes_console_t* console, size_t* out_frames) {
    if (out_frames != NULL) {
        *out_frames = console == NULL ? 0U : FES_AUDIO_FRAMES_PER_STEP;
    }
    return console == NULL ? NULL : console->pcm;
}
