#ifndef FES_CONSOLE_H
#define FES_CONSOLE_H

#include "fes/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Console life cycle and the per-frame loop:
 *
 *     fes_set_input(console, 0, buttons);
 *     fes_step_frame(console);
 *     ... fes_get_framebuffer_indices() / fes_convert_rgba8888() ...
 *     ... fes_get_audio_pcm() ...
 *
 * A console may be used from any thread, but only from one at a time. Creating, destroying, loading,
 * and resetting consoles must not run concurrently even for different consoles, because they share
 * WAMR's global runtime.
 */

/* `config` may be NULL for the defaults. */
fes_status_t fes_create(const fes_config_t* config, fes_console_t** out_console);
/* Does nothing inside a host callback of the same console. */
void fes_destroy(fes_console_t* console);

/* ---- Cartridge ---- */

/*
 * Identifies a .wasm, .fes, or .fes.png image and reads its metadata, without a console. This checks
 * the container (PNG chunks and CRCs, feSC header) and the outline of the WebAssembly module: its
 * header, section sizes, and memory and table declarations.
 *
 * It does NOT validate the module itself. Code, imports, required exports, and signatures are only
 * checked by fes_load_cartridge(), which may therefore refuse an image that passes here. The size
 * limits of normal mode are not applied either.
 */
fes_status_t fes_cart_inspect(const void* data, size_t size, fes_cart_info_t* out_info);

/*
 * Loads a cartridge and boots it: start section, `_initialize` or `__wasm_call_ctors` if exported,
 * then fes_init(). `data` is copied.
 *
 * Restore a previous save with fes_save_import() before the first frame, or pass it to
 * fes_load_cartridge_with_save() if fes_init() must already see it. Without non-empty save data
 * passed that way (so always with fes_load_cartridge()), the `save_bytes` of the metadata is only a
 * wish: save data starts out as that many zeros, but if the host does not confirm the size, or it
 * exceeds the limit of the mode, loading still succeeds and the save data is empty (size 0).
 *
 * Passed save data is not confirmed. If it exceeds the limit of the mode (FES_SAVE_CONFIRM_BYTES,
 * or INT32_MAX in developer mode), loading fails with FES_ERR_LIMIT.
 *
 * If the image or the save data is rejected, or memory runs out (FES_ERR_OUT_OF_MEMORY, also when
 * allocating the save data), the current cartridge and its save data are untouched. That includes
 * exports with a wrong signature. If the new cartridge crashes while booting, FES_ERR_TRAP is
 * returned and no cartridge is loaded.
 */
fes_status_t fes_load_cartridge(fes_console_t* console, const void* data, size_t size);
fes_status_t fes_load_cartridge_with_save(
    fes_console_t* console,
    const void* data,
    size_t size,
    const void* save_data,
    size_t save_size
);
/* Does nothing inside a host callback. */
void fes_unload_cartridge(fes_console_t* console);

/* Returns NULL when no cartridge is loaded. */
const fes_cart_info_t* fes_get_cart_info(const fes_console_t* console);

/* Hard reset: everything except save data returns to its power-on state, then the cartridge boots.
 */
fes_status_t fes_reset(fes_console_t* console);

/* Takes effect for the next cartridge that is loaded. */
void fes_set_dev_mode(fes_console_t* console, bool dev_mode);
/* Whether the loaded cartridge runs in developer mode; without one, the setting for the next. */
bool fes_is_dev_mode(const fes_console_t* console);

/* ---- Frame loop ---- */

/*
 * Sets the buttons (FES_BTN_*) that the next frame sees. They stay set until changed. Resetting,
 * loading a state, and changing cartridges do not affect them, so a host that rewinds or replays
 * must set the input before every frame.
 */
fes_status_t fes_set_input(fes_console_t* console, uint32_t player, uint8_t buttons);

/*
 * Runs one 60 Hz frame. After a crash it returns FES_ERR_TRAP, and keeps doing so without running
 * the cartridge until fes_reset(), fes_state_load(), or another cartridge recovers the console.
 */
fes_status_t fes_step_frame(fes_console_t* console);

/* Frames completed since power-on. */
uint64_t fes_get_frame_count(const fes_console_t* console);
bool fes_is_faulted(const fes_console_t* console);

/* Details about the last failed call, or "". Valid until the next call. */
const char* fes_get_last_error(const fes_console_t* console);

/* ---- Output of the last frame ---- */

/* FES_SCREEN_WIDTH * FES_SCREEN_HEIGHT master palette indices (0..63), row by row. */
const uint8_t* fes_get_framebuffer_indices(const fes_console_t* console);

/*
 * Convert the frame with the built-in 2C02 palette. `stride_bytes` is the distance between rows and
 * at least FES_SCREEN_WIDTH * 4. RGBA8888 is the byte order R, G, B, A; XRGB8888 is a native-endian
 * uint32_t 0x00RRGGBB, as libretro expects.
 */
fes_status_t fes_convert_rgba8888(const fes_console_t* console, void* out, size_t stride_bytes);
fes_status_t fes_convert_xrgb8888(const fes_console_t* console, void* out, size_t stride_bytes);

/* Interleaved stereo. Always FES_AUDIO_FRAMES_PER_STEP frames; `out_frames` may be NULL. */
const int16_t* fes_get_audio_pcm(const fes_console_t* console, size_t* out_frames);

#ifdef __cplusplus
}
#endif

#endif /* FES_CONSOLE_H */
