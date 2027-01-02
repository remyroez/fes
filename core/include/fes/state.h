#ifndef FES_STATE_H
#define FES_STATE_H

#include "fes/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * ---- Save states ----
 *
 * A state is a complete, deterministic snapshot of the console between two frames. It does not
 * include persistent save data, host settings, the input set for the next frame, or the last frame's
 * picture and sound. To replay a state exactly, start from the same save data and call
 * fes_set_input() before every frame. Save states need a loaded cartridge and fail with
 * FES_ERR_BAD_CONTEXT inside host callbacks.
 */

/*
 * Exact size of the next fes_state_save(), or 0 without a cartridge. Outside developer mode it is
 * constant while a cartridge is loaded. In developer mode it grows once the cartridge exceeds the
 * normal limits for linear memory or CHR banks.
 *
 * Also 0 if the state is too large to be represented: its total size exceeds SIZE_MAX (within reach
 * of developer mode on 32-bit hosts), or its globals and tables exceed UINT32_MAX bytes.
 */
size_t fes_state_size(const fes_console_t* console);

/*
 * `out_written` may be NULL. Fails with FES_ERR_TRAP on a crashed console, and with FES_ERR_LIMIT
 * where fes_state_size() returns 0 because the state is too large. In both cases, and if `size` is
 * too small, nothing is written to `out`.
 */
fes_status_t fes_state_save(fes_console_t* console, void* out, size_t size, size_t* out_written);

/*
 * Atomic: on failure, the console is unchanged. Bytes after the state are ignored. Also recovers a
 * crashed console.
 */
fes_status_t fes_state_load(fes_console_t* console, const void* data, size_t size);

/*
 * ---- Persistent save data (SRAM) ----
 */

/*
 * The current save data and its size. The pointer never changes while the size stays within
 * FES_SAVE_AUTO_BYTES, and at least that many bytes are always readable and writable through it (as
 * libretro's retro_get_memory_data() needs).
 */
uint8_t* fes_save_data(fes_console_t* console, size_t* out_size);

/*
 * Replaces the save data with a file from an earlier session. The host is trusted, so nothing is
 * confirmed, but more than FES_SAVE_CONFIRM_BYTES needs developer mode, and INT32_MAX bytes are the
 * limit even there.
 */
fes_status_t fes_save_import(fes_console_t* console, const void* data, size_t size);

/* Whether the cartridge wrote save data since the last fes_save_clear_dirty(). */
bool fes_save_is_dirty(const fes_console_t* console);
void fes_save_clear_dirty(fes_console_t* console);

/* Returns true once for each group of fes_save_commit() calls: the host should flush to disk. */
bool fes_save_take_commit_request(fes_console_t* console);

#ifdef __cplusplus
}
#endif

#endif /* FES_STATE_H */
