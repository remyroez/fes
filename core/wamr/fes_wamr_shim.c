/* wasm_runtime.h must come first: it defines the types that wasm_export.h only forward-declares. */
#include "wasm_runtime.h"

#include "fes_wamr_shim.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#if WASM_ENABLE_INTERP == 0 || WASM_ENABLE_GC != 0 || WASM_ENABLE_MULTI_MODULE != 0 || \
    WASM_ENABLE_SHARED_MEMORY != 0 || WASM_ENABLE_MEMORY64 != 0 ||                     \
    WASM_MEM_ALLOC_WITH_USAGE == 0 || WASM_ENABLE_BULK_MEMORY == 0 ||                  \
    WASM_ENABLE_REF_TYPES == 0 || WASM_ENABLE_SIMD != 0
#  error "fes_wamr_shim.c does not support this WAMR configuration"
#endif

/* ---- Allocator ---- */

#if SIZE_MAX > UINT32_MAX
#  define FES_BLOCK_MAX UINT32_MAX
#else
#  define FES_BLOCK_MAX (UINT32_MAX - 16U)
#endif

/* Precedes every linear memory so that growing it can zero exactly the new part. */
typedef union fes_block_header {
    struct {
        uint32_t size;
    } info;
    uint64_t align[2];
} fes_block_header_t;

static void* fes_block_data(fes_block_header_t* header) {
    return header + 1;
}

static fes_block_header_t* fes_block_header(void* block) {
    return (fes_block_header_t*)block - 1;
}

void* fes_wamr_memory_alloc(uint32_t size) {
    if (size == 0U || size >= FES_BLOCK_MAX) {
        return NULL;
    }
    fes_block_header_t* header = (fes_block_header_t*)calloc(1U, sizeof(*header) + size);
    if (header == NULL) {
        return NULL;
    }
    header->info.size = size;
    return fes_block_data(header);
}

void fes_wamr_memory_free(void* block) {
    if (block != NULL) {
        free(fes_block_header(block));
    }
}

static void* fes_wamr_malloc(mem_alloc_usage_t usage, unsigned int size) {
    return usage == Alloc_For_LinearMemory ? fes_wamr_memory_alloc(size) : malloc(size);
}

static void* fes_wamr_realloc(
    mem_alloc_usage_t usage,
    bool full_size_mmaped,
    void* ptr,
    unsigned int size
) {
    (void)full_size_mmaped;
    if (usage != Alloc_For_LinearMemory) {
        return realloc(ptr, size);
    }
    if (ptr == NULL) {
        return fes_wamr_memory_alloc(size);
    }
    if (size == 0U || size >= FES_BLOCK_MAX) {
        return NULL;
    }
    fes_block_header_t* header =
        (fes_block_header_t*)realloc(fes_block_header(ptr), sizeof(*header) + size);
    if (header == NULL) {
        return NULL;
    }
    uint8_t* data = (uint8_t*)fes_block_data(header);
    if (size > header->info.size) {
        memset(data + header->info.size, 0, size - header->info.size);
    }
    header->info.size = size;
    return data;
}

static void fes_wamr_free(mem_alloc_usage_t usage, void* ptr) {
    if (usage == Alloc_For_LinearMemory) {
        fes_wamr_memory_free(ptr);
    } else {
        free(ptr);
    }
}

void fes_wamr_set_allocator(RuntimeInitArgs* args) {
    /* WAMR takes the callbacks as void*, which only POSIX (not ISO C) lets us cast directly. */
    void* (*malloc_fn)(mem_alloc_usage_t, unsigned int) = fes_wamr_malloc;
    void* (*realloc_fn)(mem_alloc_usage_t, bool, void*, unsigned int) = fes_wamr_realloc;
    void (*free_fn)(mem_alloc_usage_t, void*) = fes_wamr_free;
    args->mem_alloc_type = Alloc_With_Allocator;
    memcpy(&args->mem_alloc_option.allocator.malloc_func, &malloc_fn, sizeof(void*));
    memcpy(&args->mem_alloc_option.allocator.realloc_func, &realloc_fn, sizeof(void*));
    memcpy(&args->mem_alloc_option.allocator.free_func, &free_fn, sizeof(void*));
}

/* ---- Entry points ---- */

fes_wamr_autorun_t fes_wamr_detach_autorun(wasm_module_t module) {
    /* Nothing looks this name up, so it does not matter if the module exports it as well. */
    static char detached_name[] = "fes.detached";

    WASMModule* m = (WASMModule*)module;
    uint32_t initialize = FES_WAMR_NO_FUNCTION;
    uint32_t ctors = FES_WAMR_NO_FUNCTION;
    for (uint32_t i = 0U; i < m->export_count; ++i) {
        WASMExport* e = &m->exports[i];
        if (e->kind != EXPORT_KIND_FUNC) {
            continue;
        }
        /* Export names point into the module's string storage and are never freed one by one. */
        if (strcmp(e->name, "_initialize") == 0) {
            initialize = e->index;
        } else if (strcmp(e->name, "__wasm_call_ctors") == 0) {
            ctors = e->index;
            e->name = detached_name;
        } else if (strcmp(e->name, "__post_instantiate") == 0) {
            e->name = detached_name;
        }
    }
    /* A reactor's _initialize calls the constructors itself. */
    const bool is_ctors = initialize == FES_WAMR_NO_FUNCTION;
    const fes_wamr_autorun_t autorun = {
        .start = m->start_function,
        .initialize = is_ctors ? ctors : initialize,
        .is_ctors = is_ctors,
    };
    m->start_function = FES_WAMR_NO_FUNCTION;
    return autorun;
}

wasm_function_inst_t fes_wamr_function_at(wasm_module_inst_t inst, uint32_t index) {
    WASMModuleInstance* mi = (WASMModuleInstance*)inst;
    return index < mi->e->function_count ? (wasm_function_inst_t)&mi->e->functions[index] : NULL;
}

/* ---- Linear memory ---- */

static WASMMemoryInstance* fes_memory(wasm_module_inst_t inst) {
    WASMModuleInstance* mi = (WASMModuleInstance*)inst;
    return mi->memory_count == 1U ? mi->memories[0] : NULL;
}

bool fes_wamr_memory_get(wasm_module_inst_t inst, fes_wamr_memory_t* out) {
    const WASMMemoryInstance* m = fes_memory(inst);
    if (m == NULL) {
        return false;
    }
    /* WAMR merges all pages into a single large one if the module never uses memory.size/grow. */
    out->data = m->memory_data;
    out->size = (uint64_t)m->num_bytes_per_page * m->cur_page_count;
    out->max_size = (uint64_t)m->num_bytes_per_page * m->max_page_count;
    return true;
}

void fes_wamr_memory_replace(wasm_module_inst_t inst, void* block, uint32_t size) {
    WASMMemoryInstance* m = fes_memory(inst);
    if (m == NULL || (block == NULL) != (size == 0U)) {
        return;
    }
    fes_wamr_memory_free(m->memory_data);
    m->memory_data = (uint8_t*)block;
    m->memory_data_end = size == 0U ? NULL : m->memory_data + size;
    m->heap_data = m->memory_data_end; /* FES never creates WAMR's host-managed heap. */
    m->heap_data_end = m->memory_data_end;
    m->memory_data_size = size;
    m->cur_page_count = m->num_bytes_per_page == 0U ? 0U : size / m->num_bytes_per_page;
}

/*
 * ---- Globals, tables, and segment flags ----
 *
 * WAMR allocates `max_size` elements for every table; it never reallocates one that grows.
 */

static void fes_put32(uint8_t** out, uint32_t value) {
    for (uint32_t i = 0U; i < 4U; ++i) {
        *(*out)++ = (uint8_t)(value >> (8U * i));
    }
}

static uint32_t fes_get32(const uint8_t** in) {
    uint32_t value = 0U;
    for (uint32_t i = 0U; i < 4U; ++i) {
        value |= (uint32_t)((*in)[i]) << (8U * i);
    }
    *in += 4;
    return value;
}

static void fes_put64(uint8_t** out, uint64_t value) {
    fes_put32(out, (uint32_t)value);
    fes_put32(out, (uint32_t)(value >> 32U));
}

static uint64_t fes_get64(const uint8_t** in) {
    const uint64_t low = fes_get32(in);
    return low | ((uint64_t)fes_get32(in) << 32U);
}

/*
 * Globals live in `global_data` in host byte order, packed without alignment. References are 32-bit
 * function indices or NULL_REF. Without SIMD, everything is 4 or 8 bytes wide.
 */
static uint64_t fes_global_get(const WASMModuleInstance* mi, const WASMGlobalInstance* global) {
    const uint8_t* at = mi->global_data + global->data_offset;
    if (wasm_value_type_size(global->type) == sizeof(uint64_t)) {
        uint64_t value;
        memcpy(&value, at, sizeof(value));
        return value;
    }
    uint32_t value;
    memcpy(&value, at, sizeof(value));
    return value;
}

static void fes_global_set(
    WASMModuleInstance* mi,
    const WASMGlobalInstance* global,
    uint64_t value
) {
    uint8_t* at = mi->global_data + global->data_offset;
    if (wasm_value_type_size(global->type) == sizeof(uint64_t)) {
        memcpy(at, &value, sizeof(value));
    } else {
        const uint32_t narrow = (uint32_t)value;
        memcpy(at, &narrow, sizeof(narrow));
    }
}

static uint64_t fes_global_read(const WASMGlobalInstance* global, const uint8_t** in) {
    return wasm_value_type_size(global->type) == sizeof(uint64_t) ? fes_get64(in) : fes_get32(in);
}

/* Whether a global or table element of type `type` can hold `value`. */
static bool fes_reference_is_valid(const WASMModuleInstance* mi, uint8_t type, uint32_t value) {
    if (value == NULL_REF) {
        return true;
    }
    if (type == VALUE_TYPE_EXTERNREF) {
        /* There are no host references, but WAMR turns "ref.null" in active element segments into 0
         * instead of NULL_REF. */
        return value == 0U;
    }
    return value < mi->e->function_count;
}

/*
 * WAMR packs table instances behind each other without alignment, so their fields must not be
 * accessed through the struct type.
 */
static uint8_t* fes_table(const WASMModuleInstance* mi, uint32_t index) {
    uint8_t* table;
    memcpy(&table, (const uint8_t*)mi->tables + index * sizeof(table), sizeof(table));
    return table;
}

static uint32_t fes_table_get(const uint8_t* table, size_t offset) {
    uint32_t value;
    memcpy(&value, table + offset, sizeof(value));
    return value;
}

static void fes_table_set(uint8_t* table, size_t offset, uint32_t value) {
    memcpy(table + offset, &value, sizeof(value));
}

#define FES_TABLE_SIZE offsetof(WASMTableInstance, cur_size)
#define FES_TABLE_CAPACITY offsetof(WASMTableInstance, max_size)

/* As declared. Tables never shrink below this. */
static const WASMTableType* fes_table_type(const WASMModuleInstance* mi, uint32_t index) {
    const uint32_t imported = mi->module->import_table_count;
    return index < imported ? &mi->module->import_tables[index].u.table.table_type
                            : &mi->module->tables[index - imported].table_type;
}

/* Elements are as wide as a pointer, but hold 32-bit function indices or NULL_REF. */
static size_t fes_element_offset(uint32_t index) {
    return offsetof(WASMTableInstance, elems) + index * sizeof(table_elem_type_t);
}

static uint32_t fes_element_get(const uint8_t* table, uint32_t index) {
    table_elem_type_t element;
    memcpy(&element, table + fes_element_offset(index), sizeof(element));
    return (uint32_t)element;
}

static void fes_element_set(uint8_t* table, uint32_t index, uint32_t value) {
    const table_elem_type_t element = value;
    memcpy(table + fes_element_offset(index), &element, sizeof(element));
}

uint32_t fes_wamr_globals_size(wasm_module_inst_t inst) {
    return ((WASMModuleInstance*)inst)->global_data_size;
}

bool fes_wamr_aux_size(wasm_module_inst_t inst, uint64_t max, uint64_t* out) {
    const WASMModuleInstance* mi = (const WASMModuleInstance*)inst;
    uint64_t size = 0U;
    bool fits = fes_size_add(&size, mi->global_data_size, max);
    for (uint32_t i = 0U; fits && i < mi->table_count; ++i) {
        const uint32_t capacity = fes_table_get(fes_table(mi, i), FES_TABLE_CAPACITY);
        fits = fes_size_add_table(&size, capacity, max);
    }
    fits = fits && fes_size_add(&size, mi->module->data_seg_count, max) &&
           fes_size_add(&size, mi->module->table_seg_count, max);
    *out = fits ? size : 0U;
    return fits;
}

void fes_wamr_aux_save(wasm_module_inst_t inst, uint8_t* out) {
    const WASMModuleInstance* mi = (const WASMModuleInstance*)inst;
    for (uint32_t i = 0U; i < mi->e->global_count; ++i) {
        const WASMGlobalInstance* global = &mi->e->globals[i];
        const uint64_t value = fes_global_get(mi, global);
        if (wasm_value_type_size(global->type) == sizeof(uint64_t)) {
            fes_put64(&out, value);
        } else {
            fes_put32(&out, (uint32_t)value);
        }
    }
    for (uint32_t i = 0U; i < mi->table_count; ++i) {
        const uint8_t* table = fes_table(mi, i);
        const uint32_t capacity = fes_table_get(table, FES_TABLE_CAPACITY);
        const uint32_t size = fes_table_get(table, FES_TABLE_SIZE);
        fes_put32(&out, size);
        for (uint32_t k = 0U; k < capacity; ++k) {
            fes_put32(&out, k < size ? fes_element_get(table, k) : NULL_REF);
        }
    }
    for (uint32_t i = 0U; i < mi->module->data_seg_count; ++i) {
        *out++ = bh_bitmap_get_bit(mi->e->common.data_dropped, i) != 0 ? 1U : 0U;
    }
    for (uint32_t i = 0U; i < mi->module->table_seg_count; ++i) {
        *out++ = bh_bitmap_get_bit(mi->e->common.elem_dropped, i) != 0 ? 1U : 0U;
    }
}

bool fes_wamr_aux_check(wasm_module_inst_t inst, const uint8_t* in) {
    const WASMModuleInstance* mi = (const WASMModuleInstance*)inst;
    for (uint32_t i = 0U; i < mi->e->global_count; ++i) {
        const WASMGlobalInstance* global = &mi->e->globals[i];
        const uint64_t value = fes_global_read(global, &in);
        /* Constants have the same value in every instance of a module. */
        if (!global->is_mutable && value != fes_global_get(mi, global)) {
            return false;
        }
        const bool reference =
            global->type == VALUE_TYPE_FUNCREF || global->type == VALUE_TYPE_EXTERNREF;
        if (reference && !fes_reference_is_valid(mi, global->type, (uint32_t)value)) {
            return false;
        }
    }
    for (uint32_t i = 0U; i < mi->table_count; ++i) {
        const WASMTableType* type = fes_table_type(mi, i);
        const uint32_t capacity = fes_table_get(fes_table(mi, i), FES_TABLE_CAPACITY);
        const uint32_t size = fes_get32(&in);
        if (size < type->init_size || size > capacity) {
            return false;
        }
        for (uint32_t k = 0U; k < capacity; ++k) {
            const uint32_t element = fes_get32(&in);
            if (k < size ? !fes_reference_is_valid(mi, type->elem_type, element)
                         : element != NULL_REF) {
                return false;
            }
        }
    }
    /* Instantiation uses up all segments that are not passive, and nothing restores a segment. */
    for (uint32_t i = 0U; i < mi->module->data_seg_count; ++i) {
        const uint8_t lowest = mi->module->data_segments[i]->is_passive ? 0U : 1U;
        const uint8_t dropped = *in++;
        if (dropped < lowest || dropped > 1U) {
            return false;
        }
    }
    for (uint32_t i = 0U; i < mi->module->table_seg_count; ++i) {
        const uint32_t mode = mi->module->table_segments[i].mode;
        const uint8_t lowest =
            wasm_elem_is_passive(mode) && !wasm_elem_is_declarative(mode) ? 0U : 1U;
        const uint8_t dropped = *in++;
        if (dropped < lowest || dropped > 1U) {
            return false;
        }
    }
    return true;
}

static void fes_load_flag(bh_bitmap* bitmap, uint32_t index, uint8_t value) {
    if (value != 0U) {
        bh_bitmap_set_bit(bitmap, index);
    } else {
        bh_bitmap_clear_bit(bitmap, index);
    }
}

void fes_wamr_aux_load(wasm_module_inst_t inst, const uint8_t* in) {
    WASMModuleInstance* mi = (WASMModuleInstance*)inst;
    for (uint32_t i = 0U; i < mi->e->global_count; ++i) {
        const WASMGlobalInstance* global = &mi->e->globals[i];
        fes_global_set(mi, global, fes_global_read(global, &in));
    }
    for (uint32_t i = 0U; i < mi->table_count; ++i) {
        uint8_t* table = fes_table(mi, i);
        const uint32_t capacity = fes_table_get(table, FES_TABLE_CAPACITY);
        fes_table_set(table, FES_TABLE_SIZE, fes_get32(&in));
        for (uint32_t k = 0U; k < capacity; ++k) {
            fes_element_set(table, k, fes_get32(&in));
        }
    }
    for (uint32_t i = 0U; i < mi->module->data_seg_count; ++i) {
        fes_load_flag(mi->e->common.data_dropped, i, *in++);
    }
    for (uint32_t i = 0U; i < mi->module->table_seg_count; ++i) {
        fes_load_flag(mi->e->common.elem_dropped, i, *in++);
    }
}
