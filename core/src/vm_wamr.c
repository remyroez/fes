/* The only file of libfes that knows about WAMR. */

#include "internal.h"

#include "fes_wamr_shim.h"

#include <stdlib.h>

#define FES_VM_MODULE_NAME "fes"
#define FES_VM_STACK_BYTES (256U * 1024U) /* Operand stack and call frames. */
#define FES_VM_MAX_BINDINGS 96U
/* Table size limit outside developer mode; each element takes 4 bytes of every save state. */
#define FES_VM_MAX_TABLE_ELEMENTS 65536U
/* WAMR passes allocation sizes as 32-bit integers, so 65536 pages are out of reach. */
#define FES_VM_MAX_PAGES_DEV 65535U

struct fes_vm {
    fes_console_t* console;
    bool dev_mode;
    uint32_t min_pages;
    uint8_t* binary; /* WAMR keeps pointers into the binary and modifies it while loading. */
    wasm_module_t module;
    fes_wamr_autorun_t autorun;
    wasm_module_inst_t instance;
    wasm_exec_env_t exec_env;
    wasm_function_inst_t entries[FES_VM_ENTRY_COUNT];
};

typedef struct fes_vm_entry_info {
    const char* name;
    uint32_t param_count;
    bool required;
} fes_vm_entry_info_t;

static const fes_vm_entry_info_t fes_vm_entry_infos[FES_VM_ENTRY_COUNT] = {
    [FES_VM_ENTRY_INIT] = {"fes_init", 0U, true},
    [FES_VM_ENTRY_UPDATE] = {"fes_update", 0U, true},
    [FES_VM_ENTRY_ON_SPRITE0_HIT] = {"fes_on_sprite0_hit", 2U, false},
    [FES_VM_ENTRY_ON_SCANLINE] = {"fes_on_scanline", 1U, false},
    [FES_VM_ENTRY_ON_DMC_FINISH] = {"fes_on_dmc_finish", 0U, false},
};

/* ---- Host functions ---- */

/*
 * Every import goes through this "raw" native: WAMR passes the arguments as an array and finds the
 * result in its first element, so no per-ABI trampolines are involved.
 */
static void fes_vm_dispatch(wasm_exec_env_t exec_env, uint64_t* raw) {
    const fes_vm_binding_t* binding =
        (const fes_vm_binding_t*)wasm_runtime_get_function_attachment(exec_env);
    fes_vm_t* vm = (fes_vm_t*)wasm_runtime_get_user_data(exec_env);

    int32_t args[FES_VM_MAX_ARGS] = {0};
    const char* signature = binding->signature + 1;
    for (size_t i = 0U; *signature == 'i' && i < FES_VM_MAX_ARGS; ++i, ++signature) {
        memcpy(&args[i], &raw[i], sizeof(args[i]));
    }

    const bool allowed = (binding->phases & FES_IN(vm->console->phase)) != 0U;
    const int64_t result = allowed ? binding->fn(vm->console, args) : FES_ERR_BAD_CONTEXT;

    const char result_type = signature[1]; /* After the closing parenthesis. */
    if (result_type == 'I') {
        memcpy(raw, &result, sizeof(result));
    } else if (result_type == 'i') {
        const int32_t narrow = (int32_t)result;
        memcpy(raw, &narrow, sizeof(narrow));
    }
}

/* ---- Global runtime ---- */

static uint32_t fes_runtime_users;
static NativeSymbol fes_runtime_symbols[FES_VM_MAX_BINDINGS]; /* WAMR sorts and references it. */

static bool fes_runtime_acquire(void) {
    if (fes_runtime_users > 0U) {
        ++fes_runtime_users;
        return true;
    }
    if (fes_vm_binding_count > FES_VM_MAX_BINDINGS) {
        return false;
    }
    RuntimeInitArgs init;
    memset(&init, 0, sizeof(init));
    fes_wamr_set_allocator(&init);
    init.running_mode = Mode_Interp;
    if (!wasm_runtime_full_init(&init)) {
        return false;
    }
    wasm_runtime_set_log_level(WASM_LOG_LEVEL_FATAL); /* Errors are returned, not printed. */

    void (*dispatch)(wasm_exec_env_t, uint64_t*) = fes_vm_dispatch;
    for (size_t i = 0U; i < fes_vm_binding_count; ++i) {
        const fes_vm_binding_t* binding = &fes_vm_bindings[i];
        NativeSymbol* symbol = &fes_runtime_symbols[i];
        memset(symbol, 0, sizeof(*symbol));
        symbol->symbol = binding->name;
        symbol->signature = binding->signature;
        memcpy(&symbol->func_ptr, &dispatch, sizeof(symbol->func_ptr));
        memcpy(&symbol->attachment, &binding, sizeof(symbol->attachment));
    }
    if (!wasm_runtime_register_natives_raw(
            FES_VM_MODULE_NAME, fes_runtime_symbols, (uint32_t)fes_vm_binding_count
        )) {
        wasm_runtime_destroy();
        return false;
    }
    fes_runtime_users = 1U;
    return true;
}

static void fes_runtime_release(void) {
    if (--fes_runtime_users == 0U) {
        (void)wasm_runtime_unregister_natives(FES_VM_MODULE_NAME, fes_runtime_symbols);
        wasm_runtime_destroy();
    }
}

/* ---- Loading ---- */

static bool fes_vm_binding_exists(const char* name) {
    for (size_t i = 0U; i < fes_vm_binding_count; ++i) {
        if (strcmp(fes_vm_bindings[i].name, name) == 0) {
            return true;
        }
    }
    return false;
}

static fes_status_t fes_vm_check_imports(const fes_vm_t* vm, fes_error_t* error) {
    const int32_t count = wasm_runtime_get_import_count(vm->module);
    for (int32_t i = 0; i < count; ++i) {
        wasm_import_t import;
        memset(&import, 0, sizeof(import));
        wasm_runtime_get_import_type(vm->module, i, &import);
        if (strcmp(import.module_name, FES_VM_MODULE_NAME) != 0 ||
            import.kind != WASM_IMPORT_EXPORT_KIND_FUNC || !fes_vm_binding_exists(import.name)) {
            return fes_error_set(
                error,
                FES_ERR_UNSUPPORTED,
                "import %.64s.%.64s is not available to cartridges",
                import.module_name,
                import.name
            );
        }
        if (!import.linked) {
            return fes_error_set(
                error, FES_ERR_BAD_FORMAT, "import fes.%.64s has the wrong signature", import.name
            );
        }
    }
    return FES_OK;
}

static bool fes_vm_exports_memory(const fes_vm_t* vm) {
    const int32_t count = wasm_runtime_get_export_count(vm->module);
    for (int32_t i = 0; i < count; ++i) {
        wasm_export_t export_type;
        memset(&export_type, 0, sizeof(export_type));
        wasm_runtime_get_export_type(vm->module, i, &export_type);
        if (export_type.kind == WASM_IMPORT_EXPORT_KIND_MEMORY &&
            strcmp(export_type.name, "memory") == 0) {
            return true;
        }
    }
    return false;
}

static bool fes_vm_has_signature(
    wasm_module_inst_t instance,
    wasm_function_inst_t function,
    uint32_t param_count
) {
    wasm_valkind_t types[2];
    if (param_count > sizeof(types) / sizeof(types[0]) ||
        wasm_func_get_param_count(function, instance) != param_count ||
        wasm_func_get_result_count(function, instance) != 0U) {
        return false;
    }
    wasm_func_get_param_types(function, instance, types);
    for (uint32_t i = 0U; i < param_count; ++i) {
        if (types[i] != WASM_I32) {
            return false;
        }
    }
    return true;
}

static const char* fes_vm_initialize_name(const fes_vm_t* vm) {
    return vm->autorun.is_ctors ? "__wasm_call_ctors" : "_initialize";
}

/*
 * Creates an instance and checks everything that booting it is going to call. On failure `vm` is
 * unchanged.
 */
static fes_status_t fes_vm_instantiate(fes_vm_t* vm, fes_error_t* error) {
    char message[128] = "";
    const InstantiationArgs args = {
        .default_stack_size = FES_VM_STACK_BYTES,
        .host_managed_heap_size = 0U,
        .max_memory_pages = vm->dev_mode ? FES_VM_MAX_PAGES_DEV : FES_WASM_MAX_PAGES,
    };
    wasm_module_inst_t instance =
        wasm_runtime_instantiate_ex(vm->module, &args, message, sizeof(message));
    if (instance == NULL) {
        return fes_error_set(error, FES_ERR_BAD_FORMAT, "%s", message);
    }

    fes_status_t status = FES_OK;
    wasm_function_inst_t entries[FES_VM_ENTRY_COUNT];
    for (size_t i = 0U; i < FES_VM_ENTRY_COUNT && status == FES_OK; ++i) {
        const fes_vm_entry_info_t* info = &fes_vm_entry_infos[i];
        entries[i] = wasm_runtime_lookup_function(instance, info->name);
        if (entries[i] == NULL && info->required) {
            status = fes_error_set(
                error, FES_ERR_BAD_FORMAT, "cartridge does not export %s", info->name
            );
        } else if (entries[i] != NULL &&
                   !fes_vm_has_signature(instance, entries[i], info->param_count)) {
            status = fes_error_set(
                error, FES_ERR_BAD_FORMAT, "export %s has the wrong signature", info->name
            );
        }
    }
    if (status == FES_OK && vm->autorun.initialize != FES_WAMR_NO_FUNCTION &&
        !fes_vm_has_signature(
            instance, fes_wamr_function_at(instance, vm->autorun.initialize), 0U
        )) {
        status = fes_error_set(
            error,
            FES_ERR_BAD_FORMAT,
            "export %s has the wrong signature",
            fes_vm_initialize_name(vm)
        );
    }
    wasm_exec_env_t exec_env = NULL;
    if (status == FES_OK) {
        exec_env = wasm_runtime_create_exec_env(instance, FES_VM_STACK_BYTES);
        if (exec_env == NULL) {
            status = fes_error_set(error, FES_ERR_OUT_OF_MEMORY, "cannot allocate the VM stack");
        }
    }
    if (status != FES_OK) {
        wasm_runtime_deinstantiate(instance);
        return status;
    }

    if (vm->exec_env != NULL) {
        wasm_runtime_destroy_exec_env(vm->exec_env);
        wasm_runtime_deinstantiate(vm->instance);
    }
    vm->instance = instance;
    vm->exec_env = exec_env;
    memcpy(vm->entries, entries, sizeof(entries));
    wasm_runtime_set_user_data(exec_env, vm);
    return FES_OK;
}

fes_status_t fes_vm_create(
    fes_console_t* console,
    const fes_cart_image_t* image,
    bool dev_mode,
    fes_vm_t** out,
    fes_error_t* error
) {
    *out = NULL;
    const uint32_t page_limit = dev_mode ? FES_VM_MAX_PAGES_DEV : FES_WASM_MAX_PAGES;
    if (image->info.memory_min_pages > page_limit) {
        return fes_error_set(
            error,
            FES_ERR_LIMIT,
            "cartridge needs %u memory pages, but the limit is %u%s",
            image->info.memory_min_pages,
            page_limit,
            dev_mode ? "" : " outside developer mode"
        );
    }
    if (!dev_mode && image->table_max_elements > FES_VM_MAX_TABLE_ELEMENTS) {
        return fes_error_set(
            error, FES_ERR_LIMIT, "cartridge needs a table with more than 65536 elements"
        );
    }

    fes_vm_t* vm = (fes_vm_t*)calloc(1U, sizeof(*vm));
    if (vm == NULL) {
        return fes_error_set(error, FES_ERR_OUT_OF_MEMORY, "cannot allocate the VM");
    }
    if (!fes_runtime_acquire()) {
        free(vm);
        return fes_error_set(error, FES_ERR_INTERNAL, "cannot initialize the WebAssembly runtime");
    }
    vm->console = console;
    vm->dev_mode = dev_mode;
    vm->min_pages = image->info.memory_min_pages;

    fes_status_t status = FES_OK;
    vm->binary = (uint8_t*)malloc(image->wasm_size);
    if (vm->binary == NULL) {
        status = fes_error_set(error, FES_ERR_OUT_OF_MEMORY, "cannot copy the cartridge");
    }
    if (status == FES_OK) {
        char message[128] = "";
        memcpy(vm->binary, image->wasm, image->wasm_size);
        vm->module = wasm_runtime_load(
            vm->binary, (uint32_t)image->wasm_size, message, sizeof(message)
        );
        if (vm->module == NULL) {
            status = fes_error_set(error, FES_ERR_BAD_FORMAT, "%s", message);
        }
    }
    if (status == FES_OK) {
        status = fes_vm_check_imports(vm, error);
    }
    if (status == FES_OK && !fes_vm_exports_memory(vm)) {
        status = fes_error_set(error, FES_ERR_BAD_FORMAT, "cartridge does not export its memory");
    }
    if (status == FES_OK) {
        vm->autorun = fes_wamr_detach_autorun(vm->module);
        status = fes_vm_instantiate(vm, error);
    }
    if (status != FES_OK) {
        fes_vm_destroy(vm);
        return status;
    }
    *out = vm;
    return FES_OK;
}

void fes_vm_destroy(fes_vm_t* vm) {
    if (vm == NULL) {
        return;
    }
    if (vm->exec_env != NULL) {
        wasm_runtime_destroy_exec_env(vm->exec_env);
        wasm_runtime_deinstantiate(vm->instance);
    }
    if (vm->module != NULL) {
        wasm_runtime_unload(vm->module);
    }
    free(vm->binary);
    free(vm);
    fes_runtime_release();
}

fes_status_t fes_vm_reinstantiate(fes_vm_t* vm, fes_error_t* error) {
    return fes_vm_instantiate(vm, error);
}

/* ---- Execution ---- */

static fes_status_t fes_vm_run(
    fes_vm_t* vm,
    wasm_function_inst_t function,
    const char* name,
    const int32_t* args,
    uint32_t arg_count,
    int32_t instruction_limit,
    fes_error_t* error
) {
    uint32_t argv[2] = {0U};
    for (uint32_t i = 0U; i < arg_count && i < 2U; ++i) {
        argv[i] = (uint32_t)args[i];
    }
    wasm_runtime_set_instruction_count_limit(vm->exec_env, instruction_limit);
    if (wasm_runtime_call_wasm(vm->exec_env, function, arg_count, argv)) {
        return FES_OK;
    }
    static const char prefix[] = "Exception: ";
    const char* message = wasm_runtime_get_exception(vm->instance);
    if (message == NULL) {
        message = "unknown error";
    } else if (strncmp(message, prefix, sizeof(prefix) - 1U) == 0) {
        message += sizeof(prefix) - 1U;
    }
    (void)fes_error_set(error, FES_ERR_TRAP, "%s: %s", name, message);
    wasm_runtime_clear_exception(vm->instance);
    return FES_ERR_TRAP;
}

fes_status_t fes_vm_boot(fes_vm_t* vm, int32_t instruction_limit, fes_error_t* error) {
    fes_status_t status = FES_OK;
    if (vm->autorun.start != FES_WAMR_NO_FUNCTION) {
        wasm_function_inst_t start = fes_wamr_function_at(vm->instance, vm->autorun.start);
        status = fes_vm_run(vm, start, "start section", NULL, 0U, instruction_limit, error);
    }
    if (status == FES_OK && vm->autorun.initialize != FES_WAMR_NO_FUNCTION) {
        wasm_function_inst_t initialize =
            fes_wamr_function_at(vm->instance, vm->autorun.initialize);
        status = fes_vm_run(
            vm, initialize, fes_vm_initialize_name(vm), NULL, 0U, instruction_limit, error
        );
    }
    if (status == FES_OK) {
        status = fes_vm_call(vm, FES_VM_ENTRY_INIT, NULL, 0U, instruction_limit, error);
    }
    return status;
}

bool fes_vm_has(const fes_vm_t* vm, fes_vm_entry_t entry) {
    return vm->entries[entry] != NULL;
}

fes_status_t fes_vm_call(
    fes_vm_t* vm,
    fes_vm_entry_t entry,
    const int32_t* args,
    uint32_t arg_count,
    int32_t instruction_limit,
    fes_error_t* error
) {
    const char* name = fes_vm_entry_infos[entry].name;
    return fes_vm_run(vm, vm->entries[entry], name, args, arg_count, instruction_limit, error);
}

void fes_vm_trap(fes_vm_t* vm, const char* message) {
    wasm_runtime_set_exception(vm->instance, message);
}

/* ---- Memory and state ---- */

static fes_wamr_memory_t fes_vm_memory(const fes_vm_t* vm) {
    fes_wamr_memory_t memory;
    if (!fes_wamr_memory_get(vm->instance, &memory)) {
        memset(&memory, 0, sizeof(memory));
    }
    return memory;
}

uint8_t* fes_vm_span(const fes_vm_t* vm, int32_t ptr, int32_t len) {
    fes_wamr_memory_t memory;
    const uint64_t begin = (uint32_t)ptr;
    const uint64_t end = begin + (uint32_t)len;
    if (!fes_wamr_memory_get(vm->instance, &memory) || end > memory.size) {
        return NULL;
    }
    /* WAMR may leave a zero-page memory unallocated. (0, 0) is still a valid
     * empty span and callers reserve NULL for faults. No byte is accessible. */
    if (memory.data == NULL) {
        static uint8_t empty;
        return end == 0U ? &empty : NULL;
    }
    return memory.data + begin;
}

void fes_vm_get_info(const fes_vm_t* vm, fes_vm_info_t* out) {
    const fes_wamr_memory_t memory = fes_vm_memory(vm);
    out->pages = (uint32_t)(memory.size / FES_WASM_PAGE_BYTES);
    out->max_pages = (uint32_t)(memory.max_size / FES_WASM_PAGE_BYTES);
    out->globals_bytes = fes_wamr_globals_size(vm->instance);
}

/* Pages of linear memory that a state reserves, used or not. */
static uint32_t fes_vm_state_pages(uint32_t pages) {
    return pages > FES_WASM_MAX_PAGES ? pages : FES_WASM_MAX_PAGES;
}

bool fes_vm_write_state(const fes_vm_t* vm, fes_writer_t* w, uint32_t max_aux) {
    uint64_t aux_size;
    if (!fes_wamr_aux_size(vm->instance, max_aux, &aux_size)) {
        return false;
    }
    const fes_wamr_memory_t memory = fes_vm_memory(vm);
    const uint32_t pages = (uint32_t)(memory.size / FES_WASM_PAGE_BYTES);
    const uint32_t state_pages = fes_vm_state_pages(pages);
    fes_put_u32(w, pages);
    fes_put_u32(w, state_pages);
    fes_put_u32(w, (uint32_t)aux_size);
    uint8_t* aux = fes_put_span(w, aux_size);
    if (aux != NULL) {
        fes_wamr_aux_save(vm->instance, aux);
    }
    /* Linear memory exists, so its size fits. The padding is never larger than FES_WASM_MAX_PAGES. */
    fes_put_bytes(w, memory.data, (size_t)memory.size);
    fes_put_zeros(w, (size_t)((uint64_t)state_pages * FES_WASM_PAGE_BYTES - memory.size));
    return true;
}

fes_status_t fes_vm_prepare_state(const fes_vm_t* vm, fes_reader_t* r, fes_vm_snapshot_t* out) {
    memset(out, 0, sizeof(*out));
    const fes_wamr_memory_t memory = fes_vm_memory(vm);
    const uint32_t pages = fes_get_u32(r);
    const uint32_t state_pages = fes_get_u32(r);
    const uint32_t aux_size = fes_get_u32(r);
    const uint64_t size = (uint64_t)pages * FES_WASM_PAGE_BYTES;
    fes_require(r, pages >= vm->min_pages && size <= memory.max_size);
    fes_require(r, state_pages == fes_vm_state_pages(pages));
    uint64_t expected_aux_size;
    fes_require(r, fes_wamr_aux_size(vm->instance, UINT32_MAX, &expected_aux_size));
    fes_require(r, aux_size == expected_aux_size);
    if (!r->ok) {
        return FES_ERR_BAD_FORMAT;
    }
    out->aux = fes_get_span(r, aux_size);
    out->memory = fes_get_span(r, (size_t)state_pages * FES_WASM_PAGE_BYTES);
    if (!r->ok || !fes_wamr_aux_check(vm->instance, out->aux)) {
        return FES_ERR_BAD_FORMAT;
    }
    out->memory_size = (uint32_t)size;
    if (size != memory.size && size > 0U) {
        out->block = fes_wamr_memory_alloc(out->memory_size);
        if (out->block == NULL) {
            return FES_ERR_OUT_OF_MEMORY;
        }
    }
    return FES_OK;
}

void fes_vm_apply_state(fes_vm_t* vm, fes_vm_snapshot_t* snapshot) {
    fes_wamr_memory_t memory = fes_vm_memory(vm);
    if (snapshot->memory_size != memory.size) {
        fes_wamr_memory_replace(vm->instance, snapshot->block, snapshot->memory_size);
        snapshot->block = NULL;
        memory = fes_vm_memory(vm);
    }
    if (snapshot->memory_size > 0U) {
        memcpy(memory.data, snapshot->memory, snapshot->memory_size);
    }
    fes_wamr_aux_load(vm->instance, snapshot->aux);
}

void fes_vm_discard_state(fes_vm_snapshot_t* snapshot) {
    fes_wamr_memory_free(snapshot->block);
    snapshot->block = NULL;
}
