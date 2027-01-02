#ifndef FES_WAMR_SHIM_H
#define FES_WAMR_SHIM_H

/*
 * The few operations libfes needs that WAMR's public API does not offer. This is the only code that
 * depends on WAMR's internal structures; it is compiled with WAMR's own definitions so that the
 * struct layouts always match. Only core/src/vm_wamr.c may include this header.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wasm_export.h"

/* Passes WAMR an allocator that owns linear memories. See fes_wamr_memory_*(). */
void fes_wamr_set_allocator(RuntimeInitArgs* args);

/* Indices for fes_wamr_function_at(), or FES_WAMR_NO_FUNCTION. */
typedef struct fes_wamr_autorun {
    uint32_t start;      /* Start section. */
    uint32_t initialize; /* Export _initialize, or else __wasm_call_ctors. */
    bool is_ctors;       /* `initialize` is __wasm_call_ctors. */
} fes_wamr_autorun_t;
#define FES_WAMR_NO_FUNCTION UINT32_MAX

/*
 * WAMR runs the start section and some well-known exports during instantiation, where no
 * instruction limit applies. This detaches them so that libfes can call them under its own limit.
 * Must be called once, between loading and instantiating `module`.
 */
fes_wamr_autorun_t fes_wamr_detach_autorun(wasm_module_t module);

/* Returns NULL if `index` is out of range. */
wasm_function_inst_t fes_wamr_function_at(wasm_module_inst_t inst, uint32_t index);

/* ---- Linear memory. All sizes are bytes and multiples of 64 KiB. ---- */

typedef struct fes_wamr_memory {
    uint8_t* data; /* NULL while `size` is 0. Invalidated whenever the cartridge runs. */
    uint64_t size;
    uint64_t max_size;
} fes_wamr_memory_t;

/* Returns false if the instance does not have exactly one memory. */
bool fes_wamr_memory_get(wasm_module_inst_t inst, fes_wamr_memory_t* out);

/* Allocates a zeroed block for fes_wamr_memory_replace(). Returns NULL if out of memory. */
void* fes_wamr_memory_alloc(uint32_t size);
void fes_wamr_memory_free(void* block);

/* Swaps in `block` as the linear memory and frees the old one. Cannot fail. */
void fes_wamr_memory_replace(wasm_module_inst_t inst, void* block, uint32_t size);

/*
 * ---- Everything mutable besides linear memory ----
 *
 * All globals (including non-exported ones such as __stack_pointer), the current size and elements
 * of every table, and the dropped flags of data and element segments. The size and layout depend
 * only on the module, and all values are little-endian.
 */
/* Returns false if the size exceeds `max`. */
bool fes_wamr_aux_size(wasm_module_inst_t inst, uint64_t max, uint64_t* out);
void fes_wamr_aux_save(wasm_module_inst_t inst, uint8_t* out);
/*
 * Returns whether `inst` could have saved `in` (fes_wamr_aux_size() bytes): constants have their
 * value, references are valid, tables are within their limits, and segments that are gone after
 * instantiation have not come back.
 */
bool fes_wamr_aux_check(wasm_module_inst_t inst, const uint8_t* in);
void fes_wamr_aux_load(wasm_module_inst_t inst, const uint8_t* in);

uint32_t fes_wamr_globals_size(wasm_module_inst_t inst);

/*
 * Checked additions from core/src/hash.c. They are documented in core/src/internal.h, which the shim
 * cannot include. vm_wamr.c includes both headers, so the compiler compares the declarations.
 */
bool fes_size_add(uint64_t* total, uint64_t size, uint64_t max);
bool fes_size_add_table(uint64_t* total, uint32_t capacity, uint64_t max);

#endif /* FES_WAMR_SHIM_H */
