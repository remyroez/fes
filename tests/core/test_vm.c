/* WebAssembly VM: sandbox rules, limits, the runaway guard, and the system API. */

#include "test_util.h"

static void count_log(const char* utf8_msg, size_t len, void* user_data) {
    CHECK_INT(strlen(utf8_msg), len);
    ++*(int*)user_data;
}

/* Starts a builder with empty fes_init() and an open fes_update(). */
static void begin_update(wb_t* b) {
    wb_init(b);
    wb_empty(b, "fes_init");
    (void)wb_func(b, "fes_update", "()");
}

/* Loads a cartridge that must be refused with `status` and a message containing `text`. */
static void expect_rejected(wb_t* b, bool dev_mode, fes_status_t status, const char* text) {
    fes_console_t* console = console_new(dev_mode);
    CHECK_INT(console_try_load(console, b), status);
    CHECK(fes_get_cart_info(console) == NULL);
    if (strstr(fes_get_last_error(console), text) == NULL) {
        fprintf(stderr, "error is '%s', expected '%s'\n", fes_get_last_error(console), text);
        CHECK(false);
    }
    fes_destroy(console);
}

static void minimal(wb_t* b) {
    wb_init(b);
    wb_empty(b, "fes_init");
    wb_empty(b, "fes_update");
}

static void test_exports(void) {
    wb_t b;
    wb_init(&b);
    wb_empty(&b, "fes_init");
    expect_rejected(&b, false, FES_ERR_BAD_FORMAT, "fes_update");
    wb_init(&b);
    wb_empty(&b, "fes_update");
    expect_rejected(&b, false, FES_ERR_BAD_FORMAT, "fes_init");
    minimal(&b);
    b.memory_export = NULL;
    expect_rejected(&b, false, FES_ERR_BAD_FORMAT, "memory");
    minimal(&b);
    b.memory_export = "mem";
    expect_rejected(&b, false, FES_ERR_BAD_FORMAT, "memory");

    /* Wrong signatures, for required and optional exports. */
    wb_init(&b);
    wb_empty(&b, "fes_init");
    (void)wb_func(&b, "fes_update", "(i)");
    wb_end(&b);
    expect_rejected(&b, false, FES_ERR_BAD_FORMAT, "fes_update");
    minimal(&b);
    wb_empty(&b, "fes_on_scanline");
    expect_rejected(&b, false, FES_ERR_BAD_FORMAT, "fes_on_scanline");
    minimal(&b);
    (void)wb_func(&b, "fes_on_sprite0_hit", "(iI)");
    wb_end(&b);
    expect_rejected(&b, false, FES_ERR_BAD_FORMAT, "fes_on_sprite0_hit");
}

static void test_imports(void) {
    wb_t b;
    /* All documented functions exist with their documented signatures. */
    minimal(&b);
    for (size_t i = 0U; i < api_count; ++i) {
        wb_import(&b, "fes", api_table[i].name, api_table[i].signature);
    }
    fes_console_t* console = console_new(false);
    console_load(console, &b);
    fes_destroy(console);

    static const wb_import_t bad[] = {
        {"wasi_snapshot_preview1", "fd_write", "(iiii)i"},
        {"wasi_snapshot_preview1", "proc_exit", "(i)"},
        {"wasi_unstable", "random_get", "(ii)i"},
        {"env", "malloc", "(i)i"},
        {"env", "fes_log", "(ii)"},
        {"fes", "fes_does_not_exist", "()"},
        {"fes", "_fes_log", "(ii)"},
        {"fes", "", "()"},
    };
    for (size_t i = 0U; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        minimal(&b);
        wb_import(&b, bad[i].module, bad[i].name, bad[i].signature);
        expect_rejected(&b, false, FES_ERR_UNSUPPORTED, "not available");
        minimal(&b); /* Developer mode lifts limits, not the sandbox. */
        wb_import(&b, bad[i].module, bad[i].name, bad[i].signature);
        expect_rejected(&b, true, FES_ERR_UNSUPPORTED, "not available");
    }
    minimal(&b);
    wb_import(&b, "fes", "fes_log", "(iii)");
    expect_rejected(&b, false, FES_ERR_BAD_FORMAT, "signature");
    minimal(&b);
    b.import_memory = true;
    fes_console_t* other = console_new(false);
    CHECK(console_try_load(other, &b) != FES_OK);
    fes_destroy(other);
}

/* i32.const pages, memory.grow, stored at `address`. */
static void grow_memory(wb_t* b, int32_t pages, int32_t address) {
    wb_const(b, address);
    wb_const(b, pages);
    wb_op(b, 0x40U);
    wb_op(b, 0U);
    wb_store(b);
}

static void test_memory_limit(void) {
    wb_t b;
    minimal(&b);
    b.min_pages = FES_WASM_MAX_PAGES + 1U;
    expect_rejected(&b, false, FES_ERR_LIMIT, "developer mode");
    minimal(&b);
    b.table_elements = 70000U;
    expect_rejected(&b, false, FES_ERR_LIMIT, "table");

    /* A declared maximum above the limit is fine, but growing stops at the limit. */
    fes_debug_system_t system;
    for (int dev = 0; dev < 2; ++dev) {
        begin_update(&b);
        b.max_pages = 100U;
        grow_memory(&b, 30, 0);
        grow_memory(&b, 2, 4);
        grow_memory(&b, 1, 8);
        wb_end(&b);
        fes_console_t* console = console_new(dev != 0);
        console_load(console, &b);
        console_step(console, 1U);
        CHECK_INT(peek(console, 0U), 1);
        CHECK_INT(peek(console, 4U), dev != 0 ? 31 : -1);
        CHECK_INT(peek(console, 8U), dev != 0 ? 33 : 31);
        CHECK(fes_debug_get_system(console, &system));
        CHECK_INT(system.memory_pages, dev != 0 ? 34 : 32);
        CHECK_INT(system.memory_max_pages, dev != 0 ? 100 : 32);
        /* Reset returns to the initial size. */
        CHECK_INT(fes_reset(console), FES_OK);
        CHECK(fes_debug_get_system(console, &system));
        CHECK_INT(system.memory_pages, 1);
        fes_destroy(console);
    }

    minimal(&b);
    b.min_pages = FES_WASM_MAX_PAGES + 1U;
    fes_console_t* console = console_new(true);
    console_load(console, &b);
    console_step(console, 1U);
    CHECK(fes_is_dev_mode(console));
    /* The mode of a loaded cartridge is fixed. */
    fes_set_dev_mode(console, false);
    CHECK(fes_is_dev_mode(console));
    fes_unload_cartridge(console);
    CHECK(!fes_is_dev_mode(console));
    fes_destroy(console);
}

typedef struct pointer_case {
    const char* name;
    int args[6];
    size_t arg_count;
    size_t pointer; /* Index of ptr in `args`; the length follows. */
} pointer_case_t;

static uint32_t call_with(wb_t* b, const pointer_case_t* c, int32_t ptr, int32_t len) {
    int a[6];
    memcpy(a, c->args, sizeof(a));
    a[c->pointer] = ptr;
    a[c->pointer + 1U] = len;
    return wb_api(b, c->name, c->arg_count, a[0], a[1], a[2], a[3], a[4], a[5]);
}

/* No (ptr, len) pair may reach memory outside the module, or crash the cartridge. */
static void test_pointers(void) {
    static const pointer_case_t cases[] = {
        {"fes_chr_load_bank_2bpp", {0, 0, 1024}, 3U, 1U},
        {"fes_chr_load_bank_indexed", {0, 0, 4096}, 3U, 1U},
        {"fes_chr_set_tile", {0, 0, 0, 16}, 4U, 2U},
        {"fes_bg_write_tiles", {0, 0, 960}, 3U, 1U},
        {"fes_bg_write_attrs", {0, 0, 240}, 3U, 1U},
        {"fes_sfx_load_bank", {0, 32}, 2U, 0U},
        {"fes_bgm_load", {0, 32}, 2U, 0U},
        {"fes_apu_dmc_write", {0, 0, 16}, 3U, 1U},
        {"fes_save_read", {0, 0, 16}, 3U, 1U},
        {"fes_save_write", {0, 0, 16}, 3U, 1U},
    };
    enum { CASES = sizeof(cases) / sizeof(cases[0]), PAGE = 65536 };
    wb_t b;
    begin_update(&b);
    uint32_t slots[CASES][5];
    uint32_t valid[CASES];
    for (size_t i = 0U; i < CASES; ++i) {
        const pointer_case_t* c = &cases[i];
        const int len = c->args[c->pointer + 1U];
        slots[i][0] = call_with(&b, c, PAGE - len + 1, len); /* One byte too far. */
        slots[i][1] = call_with(&b, c, PAGE, len);
        slots[i][2] = call_with(&b, c, -1, len); /* 0xFFFFFFFF + len wraps around. */
        slots[i][3] = call_with(&b, c, -len, len); /* The end is exactly 2^32. */
        slots[i][4] = call_with(&b, c, INT32_MAX, len);
        valid[i] = call_with(&b, c, PAGE - len, len);
    }
    /* Negative lengths are huge ones. */
    const uint32_t negative_save = API(&b, "fes_save_write", 0, 0, -1);
    const uint32_t negative_chr = API(&b, "fes_chr_load_bank_2bpp", 0, 16, -16);
    const uint32_t negative_read = API(&b, "fes_save_read", 0, 65535, INT32_MIN);
    /* fes_log() has no result; it must ignore bad pointers. */
    (void)API(&b, "fes_log", -1, 2);
    (void)API(&b, "fes_log", 0, -1);
    (void)API(&b, "fes_log", PAGE, 1);
    wb_end(&b);
    fes_console_t* console = console_new(false);
    console_load(console, &b);
    console_step(console, 1U);
    for (size_t i = 0U; i < CASES; ++i) {
        for (size_t j = 0U; j < 5U; ++j) {
            if (result(console, slots[i][j]) != FES_ERR_FAULT) {
                fprintf(stderr, "%s, pointer %zu\n", cases[i].name, j);
                CHECK_INT(result(console, slots[i][j]), FES_ERR_FAULT);
            }
        }
        CHECK(result(console, valid[i]) != FES_ERR_FAULT);
    }
    CHECK_INT(result(console, negative_save), FES_ERR_FAULT);
    CHECK_INT(result(console, negative_chr), FES_ERR_FAULT);
    CHECK_INT(result(console, negative_read), FES_ERR_FAULT);
    CHECK_INT(fes_debug_get_log_count(console), 0);

    uint8_t byte;
    CHECK(fes_debug_read_memory(console, PAGE - 1, &byte, 1U));
    CHECK(!fes_debug_read_memory(console, PAGE, &byte, 1U));
    CHECK(!fes_debug_read_memory(console, UINT32_MAX, &byte, 1U));
    fes_destroy(console);
}

static void infinite_loop(wb_t* b) {
    wb_op(b, 0x03U); /* loop */
    wb_op(b, 0x40U);
    wb_op(b, 0x0CU); /* br 0 */
    wb_op(b, 0x00U);
    wb_op(b, WB_END);
}

/* After a crash the console refuses to run on, stays silent, and recovers with a reset. */
static void expect_crash(wb_t* b, const char* text) {
    fes_console_t* console = console_new(false);
    console_load(console, b);
    CHECK_INT(fes_step_frame(console), FES_ERR_TRAP);
    CHECK(fes_is_faulted(console));
    if (strstr(fes_get_last_error(console), text) == NULL) {
        fprintf(stderr, "error is '%s', expected '%s'\n", fes_get_last_error(console), text);
        CHECK(false);
    }
    const size_t count = fes_debug_get_log_count(console);
    CHECK(count > 0U && fes_debug_get_log(console, count - 1U)->from_console);
    CHECK_INT(fes_step_frame(console), FES_ERR_TRAP);
    CHECK_INT(fes_get_frame_count(console), 0);
    CHECK_INT(pcm_swing(console), 0);
    CHECK_INT(fes_reset(console), FES_OK);
    CHECK(!fes_is_faulted(console));
    CHECK_INT(fes_step_frame(console), FES_ERR_TRAP);
    fes_destroy(console);
}

static void test_crashes(void) {
    wb_t b;
    begin_update(&b);
    infinite_loop(&b);
    wb_end(&b);
    expect_crash(&b, "fes_update: instruction limit exceeded");

    begin_update(&b);
    wb_op(&b, WB_UNREACHABLE);
    wb_end(&b);
    expect_crash(&b, "unreachable");

    begin_update(&b);
    wb_const(&b, -4);
    wb_load(&b);
    wb_op(&b, WB_DROP);
    wb_end(&b);
    expect_crash(&b, "out of bounds");

    begin_update(&b); /* Calls itself: function 1, without imports. */
    wb_op(&b, 0x10U);
    wb_op(&b, 1U);
    wb_end(&b);
    expect_crash(&b, "stack");

    /* Cheap instructions, expensive host calls. */
    begin_update(&b);
    wb_op(&b, 0x03U);
    wb_op(&b, 0x40U);
    wb_const(&b, 0);
    wb_const(&b, 0);
    wb_const(&b, 65536);
    wb_call(&b, "fes_chr_load_bank_2bpp");
    wb_op(&b, WB_DROP);
    wb_op(&b, 0x0CU);
    wb_op(&b, 0x00U);
    wb_op(&b, WB_END);
    wb_end(&b);
    expect_crash(&b, "host work limit");

    /* Crashes while booting leave no cartridge behind. */
    static const char* const boot_names[] = {"fes_init", "_initialize", "__wasm_call_ctors"};
    for (size_t i = 0U; i < 4U; ++i) {
        wb_init(&b);
        const int bad = wb_func(&b, i < 3U ? boot_names[i] : NULL, "()");
        infinite_loop(&b);
        wb_end(&b);
        if (i == 3U) {
            b.start = bad;
        }
        if (i != 0U) {
            wb_empty(&b, "fes_init");
        }
        wb_empty(&b, "fes_update");
        expect_rejected(&b, false, FES_ERR_TRAP, "instruction limit exceeded");
    }
}

/* fes_update() that runs n iterations of a loop of 5 instructions. */
static void counting_cart(wb_t* b, int32_t iterations) {
    begin_update(b);
    b->global_count = 1U;
    wb_const(b, 0);
    wb_global_set(b, 0U);
    wb_op(b, 0x03U);
    wb_op(b, 0x40U);
    wb_global_get(b, 0U);
    wb_const(b, 1);
    wb_op(b, 0x6AU);
    wb_global_set(b, 0U);
    wb_global_get(b, 0U);
    wb_const(b, iterations);
    wb_op(b, 0x48U); /* i32.lt_s */
    wb_op(b, 0x0DU); /* br_if 0 */
    wb_op(b, 0x00U);
    wb_op(b, WB_END);
    wb_end(b);
}

/* A callback gets a hundredth of the frame's budget, whatever that is. */
static void test_callback_budget(void) {
    for (int32_t iterations = 100; iterations <= 400; iterations += 300) {
        wb_t b;
        counting_cart(&b, iterations);
        b.funcs[1].export_name = "fes_on_dmc_finish"; /* Instead of fes_update(). */
        wb_empty(&b, "fes_update");
        b.funcs[0].export_name = NULL;
        (void)wb_func(&b, "fes_init", "()");
        (void)API(&b, "fes_apu_dmc_play", 54, 0, 1, 2);
        wb_end(&b);
        fes_config_t config;
        memset(&config, 0, sizeof(config));
        config.frame_budget_ms = 1U; /* 1000 instructions per callback. */
        fes_console_t* console;
        REQUIRE(fes_create(&config, &console) == FES_OK);
        console_load(console, &b);
        CHECK_INT(fes_step_frame(console), iterations == 100 ? FES_OK : FES_ERR_TRAP);
        fes_destroy(console);
    }
}

static fes_status_t run_with_budget(int32_t iterations, uint32_t budget_ms, bool dev_mode) {
    fes_config_t config;
    memset(&config, 0, sizeof(config));
    config.frame_budget_ms = budget_ms;
    config.dev_mode = dev_mode;
    fes_console_t* console;
    REQUIRE(fes_create(&config, &console) == FES_OK);
    wb_t b;
    counting_cart(&b, iterations);
    console_load(console, &b);
    const fes_status_t status = fes_step_frame(console);
    fes_destroy(console);
    return status;
}

static void test_budget(void) {
    /* 1 ms stands for 100000 instructions; the loop executes at least 5 per iteration. */
    CHECK_INT(run_with_budget(5000, 1U, false), FES_OK);
    CHECK_INT(run_with_budget(100000, 1U, false), FES_ERR_TRAP);
    CHECK_INT(run_with_budget(100000, 20U, false), FES_OK);
    /* The defaults: 200 ms, or 2000 ms in developer mode. */
    CHECK_INT(run_with_budget(1000000, 0U, false), FES_OK);
    CHECK_INT(run_with_budget(20000000, 0U, false), FES_ERR_TRAP);
    CHECK_INT(run_with_budget(20000000, 0U, true), FES_OK);
    CHECK_INT(run_with_budget(50000000, FES_FRAME_BUDGET_UNLIMITED, true), FES_OK);
}

static void test_boot_order(void) {
    /* Each step appends its digit to the number at address 0. */
    wb_t b;
    wb_init(&b);
    static const char* const names[] = {NULL, "__wasm_call_ctors", "fes_init", "__post_instantiate"};
    for (int i = 0; i < 4; ++i) {
        const int index = wb_func(&b, names[i], "()");
        if (i == 0) {
            b.start = index;
        }
        wb_const(&b, 0);
        wb_const(&b, 0);
        wb_load(&b);
        wb_const(&b, 10);
        wb_op(&b, 0x6CU); /* i32.mul */
        wb_const(&b, i + 1);
        wb_op(&b, 0x6AU);
        wb_store(&b);
        wb_end(&b);
    }
    wb_empty(&b, "fes_update");
    fes_console_t* console = console_new(false);
    console_load(console, &b);
    CHECK_INT(peek(console, 0U), 123);
    CHECK_INT(fes_reset(console), FES_OK);
    CHECK_INT(peek(console, 0U), 123);
    fes_destroy(console);
}

/*
 * A cartridge whose initializer has the wrong type is refused before anything of it runs, and before
 * anything of the current cartridge is lost.
 */
static void test_bad_initializer(void) {
    static const char* const names[] = {"_initialize", "__wasm_call_ctors"};
    wb_t b;
    begin_update(&b);
    wb_increment(&b, 0U);
    (void)API(&b, "fes_save_write", 0, 0, 4);
    wb_end(&b);
    int messages = 0;
    fes_config_t config;
    memset(&config, 0, sizeof(config));
    config.callbacks.on_log = count_log;
    config.callbacks.user_data = &messages;
    fes_console_t* console;
    REQUIRE(fes_create(&config, &console) == FES_OK);
    console_load(console, &b);
    console_step(console, 3U);
    for (size_t i = 0U; i < 2U; ++i) {
        minimal(&b);
        b.start = wb_func(&b, NULL, "()");
        (void)API(&b, "fes_log", 0, 1);
        wb_end(&b);
        (void)wb_func(&b, names[i], "(i)");
        wb_end(&b);
        CHECK_INT(console_try_load(console, &b), FES_ERR_BAD_FORMAT);
        CHECK(strstr(fes_get_last_error(console), names[i]) != NULL);
        size_t size = 0U;
        const uint8_t* save = fes_save_data(console, &size);
        CHECK_INT(size, 4);
        CHECK_INT(save[0], 3 + (int)i);
        CHECK(fes_save_is_dirty(console));
        CHECK_INT(fes_get_frame_count(console), 3 + (int)i);
        console_step(console, 1U);
    }
    CHECK_INT(messages, 0);

    /* Names that only look like the shim's own are ordinary exports. */
    minimal(&b);
    (void)wb_func(&b, "fes.detached", "(i)");
    wb_end(&b);
    (void)wb_func(&b, "fes.detached.ctors", "(i)");
    wb_end(&b);
    (void)wb_func(&b, "__wasm_call_ctors", "()");
    wb_increment(&b, 0U);
    wb_end(&b);
    console_load(console, &b);
    CHECK_INT(peek(console, 0U), 1);
    fes_destroy(console);
}

typedef struct reentry {
    fes_console_t* console;
    int calls;
} reentry_t;

static void reenter(const char* utf8_msg, size_t len, void* user_data) {
    (void)utf8_msg;
    (void)len;
    reentry_t* r = (reentry_t*)user_data;
    ++r->calls;
    uint8_t byte = 0U;
    CHECK_INT(fes_reset(r->console), FES_ERR_BAD_CONTEXT);
    CHECK_INT(fes_step_frame(r->console), FES_ERR_BAD_CONTEXT);
    CHECK_INT(fes_load_cartridge(r->console, &byte, 1U), FES_ERR_BAD_CONTEXT);
    CHECK_INT(fes_state_save(r->console, &byte, 1U, NULL), FES_ERR_BAD_CONTEXT);
    CHECK_INT(fes_state_load(r->console, &byte, 1U), FES_ERR_BAD_CONTEXT);
    CHECK_INT(fes_save_import(r->console, &byte, 1U), FES_ERR_BAD_CONTEXT);
    fes_unload_cartridge(r->console);
    fes_destroy(r->console);
    CHECK(fes_get_cart_info(r->console) != NULL);
}

/* The log message about a crash is a host callback like any other. */
static void test_crash_reentrancy(void) {
    reentry_t r = {NULL, 0};
    fes_config_t config;
    memset(&config, 0, sizeof(config));
    config.callbacks.on_log = reenter;
    config.callbacks.user_data = &r;
    REQUIRE(fes_create(&config, &r.console) == FES_OK);
    wb_t b;
    wb_init(&b);
    (void)wb_func(&b, "fes_init", "()");
    wb_op(&b, WB_UNREACHABLE);
    wb_end(&b);
    wb_empty(&b, "fes_update");
    CHECK_INT(console_try_load(r.console, &b), FES_ERR_TRAP);
    CHECK_INT(r.calls, 1);
    CHECK(fes_get_cart_info(r.console) == NULL);

    begin_update(&b);
    wb_op(&b, WB_UNREACHABLE);
    wb_end(&b);
    console_load(r.console, &b);
    CHECK_INT(fes_step_frame(r.console), FES_ERR_TRAP);
    CHECK_INT(r.calls, 2);
    CHECK_INT(fes_reset(r.console), FES_OK);
    fes_destroy(r.console);
}

/* Each guest callback logs a different byte. Exercise the host guard while
 * WAMR and the corresponding renderer are both on the stack. */
static void reenter_renderer(const char* msg, size_t len, void* user_data) {
    reentry_t* r = (reentry_t*)user_data;
    REQUIRE(r->calls < 3 && len == 1U);
    CHECK_INT(msg[0], "SHD"[r->calls]);
    reenter(msg, len, user_data);
    CHECK(!fes_is_dev_mode(r->console));
    fes_set_dev_mode(r->console, true);
    CHECK(!fes_is_dev_mode(r->console));
    CHECK_INT(fes_set_input(r->console, 0U, FES_BTN_A), FES_OK);
    CHECK_INT(fes_save_is_dirty(r->console), r->calls == 1);
    fes_save_clear_dirty(r->console);
    CHECK_INT(fes_save_take_commit_request(r->console), r->calls == 1);
}

static void test_renderer_reentrancy(void) {
    reentry_t r = {NULL, 0};
    fes_config_t config = {0};
    config.callbacks.on_log = reenter_renderer;
    config.callbacks.user_data = &r;
    REQUIRE(fes_create(&config, &r.console) == FES_OK);
    wb_t b;
    wb_init(&b);
    uint8_t tile[16];
    memset(tile, 0xFF, sizeof(tile));
    wb_data(&b, 0U, "SHD", 3U);
    wb_data(&b, 16U, tile, sizeof(tile));
    (void)wb_func(&b, "fes_init", "()");
    (void)API(&b, "fes_chr_load_bank_2bpp", 0, 16, 16);
    (void)API(&b, "fes_spr_set", 0, 50, 60, 0, 0, 0);
    (void)API(&b, "fes_raster_watch_scanline", 10, 1);
    (void)API(&b, "fes_raster_watch_sprite0", 1);
    (void)API(&b, "fes_apu_dmc_play", 54, 0, 17, 2);
    (void)API(&b, "fes_save_write", 0, 0, 1);
    (void)API0(&b, "fes_save_commit");
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    const uint32_t held = API(&b, "fes_btn_held", 0);
    wb_if_frame(&b, 1);
    (void)API0(&b, "fes_raster_clear");
    const uint32_t limit = API(&b, "fes_save_write", 1048576, 0, 1);
    wb_end(&b);
    wb_end(&b);

    uint32_t denied[3][3];
    static const char* const names[] = {"fes_on_scanline", "fes_on_sprite0_hit", "fes_on_dmc_finish"};
    static const char* const types[] = {"(i)", "(ii)", "()"};
    for (int i = 0; i < 3; ++i) {
        (void)wb_func(&b, names[i], types[i]);
        (void)API(&b, "fes_log", i, 1);
        denied[i][0] = API0(&b, "fes_save_commit");
        denied[i][1] = API(&b, "fes_sfx_load_bank", 0, 1);
        denied[i][2] = i == 2 ? API(&b, "fes_pal_set_backdrop", 0)
                              : API(&b, "fes_apu_release", 0);
        wb_end(&b);
    }
    console_load(r.console, &b);
    console_step(r.console, 1U);
    CHECK_INT(r.calls, 3);
    CHECK_INT(result(r.console, held), 0);
    for (size_t i = 0U; i < 3U; ++i) {
        for (size_t j = 0U; j < 3U; ++j) {
            CHECK_INT(result(r.console, denied[i][j]), FES_ERR_BAD_CONTEXT);
        }
    }
    console_step(r.console, 1U);
    CHECK_INT(result(r.console, held), FES_BTN_A);
    CHECK_INT(result(r.console, limit), FES_ERR_LIMIT);
    minimal(&b);
    console_load(r.console, &b);
    CHECK(fes_is_dev_mode(r.console));
    fes_destroy(r.console);
}

static void test_input_and_system(void) {
    wb_t b;
    begin_update(&b);
    const uint32_t frame = API0(&b, "fes_frame_count");
    uint32_t held[2];
    uint32_t pressed[2];
    uint32_t released[2];
    for (int player = 0; player < 2; ++player) {
        held[player] = API(&b, "fes_btn_held", player);
        pressed[player] = API(&b, "fes_btn_pressed", player);
        released[player] = API(&b, "fes_btn_released", player);
    }
    const uint32_t bad_low = API(&b, "fes_btn_held", -1);
    const uint32_t bad_high = API(&b, "fes_btn_pressed", 2);
    wb_end(&b);
    fes_console_t* console = console_new(false);
    console_load(console, &b);

    static const uint8_t inputs[] = {0x00U, 0x81U, 0x83U, 0x42U, 0x42U, 0x00U};
    uint8_t before = 0U;
    for (size_t i = 0U; i < sizeof(inputs); ++i) {
        const uint8_t now = inputs[i];
        CHECK_INT(fes_set_input(console, 0U, now), FES_OK);
        CHECK_INT(fes_set_input(console, 1U, (uint8_t)~now), FES_OK);
        console_step(console, 1U);
        const uint8_t before1 = i == 0U ? 0U : (uint8_t)~before;
        const uint8_t now1 = (uint8_t)~now;
        CHECK_INT(result(console, frame), i);
        CHECK_INT(result(console, held[0]), now);
        CHECK_INT(result(console, pressed[0]), now & ~before);
        CHECK_INT(result(console, released[0]), before & ~now);
        CHECK_INT(result(console, held[1]), now1);
        CHECK_INT(result(console, pressed[1]), now1 & ~before1);
        CHECK_INT(result(console, released[1]), before1 & ~now1);
        before = now;
    }
    CHECK_INT(result(console, bad_low), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(result(console, bad_high), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(fes_set_input(console, 2U, 0U), FES_ERR_OUT_OF_RANGE);
    fes_destroy(console);
}

static void test_random_api(void) {
    wb_t b;
    begin_update(&b);
    const uint32_t first = API0(&b, "fes_rand_u32");
    const uint32_t second = API0(&b, "fes_rand_u32");
    (void)API(&b, "fes_rand_seed", 42);
    const uint32_t seeded = API0(&b, "fes_rand_u32");
    (void)API(&b, "fes_rand_seed", 0);
    wb_end(&b);
    fes_console_t* console = console_new(false);
    console_load(console, &b);
    console_step(console, 1U);
    const int32_t a = result(console, first);
    const int32_t c = result(console, seeded);
    CHECK(a != result(console, second) && a != c);
    /* The sequence depends on the seed alone; the seed at power-on is 0. */
    console_step(console, 1U);
    CHECK_INT(result(console, first), a);
    CHECK_INT(result(console, seeded), c);
    /* PCG32 (oneseq) test vectors: every host and version must produce the same numbers. */
    CHECK_INT((uint32_t)a, 0xE823A24EU);
    CHECK_INT((uint32_t)c, 0xC2F57BD6U);
    fes_destroy(console);
}

static void test_log(void) {
    wb_t b;
    begin_update(&b);
    static const char text[] = "ok \xE3\x83\x95 \xFF\0z";
    char wide[300];
    memset(wide, 'x', sizeof(wide));
    wb_data(&b, 0U, text, sizeof(text) - 1U);
    wb_data(&b, 1000U, wide, sizeof(wide));
    (void)API(&b, "fes_log", 0, (int)sizeof(text) - 1);
    (void)API(&b, "fes_log", 1000, 300);
    wb_end(&b);
    int messages = 0;
    fes_config_t config;
    memset(&config, 0, sizeof(config));
    config.callbacks.on_log = count_log;
    config.callbacks.user_data = &messages;
    fes_console_t* console;
    REQUIRE(fes_create(&config, &console) == FES_OK);
    console_load(console, &b);
    console_step(console, 1U);
    CHECK_INT(fes_debug_get_log_count(console), 2);
    const fes_debug_log_entry_t* entry = fes_debug_get_log(console, 0U);
    CHECK(strcmp(entry->text, "ok \xE3\x83\x95 ??z") == 0);
    CHECK(!entry->from_console);
    CHECK_INT(fes_debug_get_log(console, 1U)->length, FES_DEBUG_LOG_TEXT_MAX);
    CHECK(fes_debug_get_log(console, 2U) == NULL);
    console_step(console, 200U);
    CHECK_INT(messages, 402);
    CHECK_INT(fes_debug_get_log_count(console), FES_DEBUG_LOG_ENTRIES);
    CHECK_INT(fes_debug_get_log(console, FES_DEBUG_LOG_ENTRIES - 1U)->sequence, 401);
    CHECK_INT(fes_debug_get_log(console, 0U)->sequence, 402 - (int)FES_DEBUG_LOG_ENTRIES);
    fes_destroy(console);
}

/* Several consoles share one WAMR runtime without sharing anything else. */
static void test_two_consoles(void) {
    fes_console_t* consoles[2];
    for (int i = 0; i < 2; ++i) {
        wb_t b;
        begin_update(&b);
        b.global_count = 1U;
        wb_global_get(&b, 0U);
        wb_const(&b, i + 1);
        wb_op(&b, 0x6AU);
        wb_global_set(&b, 0U);
        wb_const(&b, 0);
        wb_global_get(&b, 0U);
        wb_store(&b);
        wb_end(&b);
        consoles[i] = console_new(false);
        console_load(consoles[i], &b);
    }
    for (uint32_t i = 0U; i < 10U; ++i) {
        console_step(consoles[0], 1U);
        console_step(consoles[1], 1U);
    }
    CHECK_INT(peek(consoles[0], 0U), 10);
    fes_destroy(consoles[0]);
    console_step(consoles[1], 1U);
    CHECK_INT(peek(consoles[1], 0U), 22);
    fes_destroy(consoles[1]);
    fes_destroy(NULL);
}

/* Damaged modules must be refused or run safely. The sanitizers do the checking. */
static void test_damaged_modules(void) {
    wb_t b;
    begin_update(&b);
    b.global_count = 2U;
    b.table_elements = 4U;
    wb_data(&b, 16U, "some initialized data", 21U);
    static const char meta[] = "{\"schema\":1,\"id\":\"fuzz\",\"save_bytes\":100}";
    wb_custom(&b, "fes.meta", meta, sizeof(meta) - 1U);
    (void)API(&b, "fes_log", 16, 21);
    (void)API(&b, "fes_spr_set", 0, 10, 10, 1, 0, 0);
    (void)API(&b, "fes_save_write", 0, 16, 21);
    wb_increment(&b, 0U);
    wb_end(&b);
    bytes_t module = wb_build(&b);
    wb_free(&b);

    fes_config_t config;
    memset(&config, 0, sizeof(config));
    config.frame_budget_ms = 1U;
    fes_console_t* console;
    REQUIRE(fes_create(&config, &console) == FES_OK);
    /* The undamaged module works, metadata included. */
    CHECK_INT(fes_load_cartridge(console, module.data, module.size), FES_OK);
    CHECK(fes_get_cart_info(console)->has_meta);
    CHECK(strcmp(fes_get_cart_info(console)->key, "fuzz") == 0);
    CHECK_INT(fes_get_cart_info(console)->save_bytes, 100);
    CHECK_INT(fes_step_frame(console), FES_OK);
    uint32_t random = 0x12345678U;
    int loaded = 0;
    for (int i = 0; i < 4000; ++i) {
        uint8_t* copy = (uint8_t*)malloc(module.size);
        REQUIRE(copy != NULL);
        memcpy(copy, module.data, module.size);
        const uint32_t changes = 1U + test_random(&random) % 3U;
        for (uint32_t j = 0U; j < changes; ++j) {
            const size_t at = 8U + test_random(&random) % (module.size - 8U);
            copy[at] = (uint8_t)test_random(&random);
        }
        if (fes_load_cartridge(console, copy, module.size) == FES_OK) {
            ++loaded;
            (void)fes_step_frame(console);
        }
        free(copy);
    }
    CHECK(loaded > 0 && loaded < 4000);
    fes_destroy(console);
    bytes_free(&module);
}

int main(void) {
    RUN(test_exports);
    RUN(test_imports);
    RUN(test_memory_limit);
    RUN(test_pointers);
    RUN(test_crashes);
    RUN(test_budget);
    RUN(test_callback_budget);
    RUN(test_boot_order);
    RUN(test_bad_initializer);
    RUN(test_crash_reentrancy);
    RUN(test_renderer_reentrancy);
    RUN(test_input_and_system);
    RUN(test_random_api);
    RUN(test_log);
    RUN(test_two_consoles);
    RUN(test_damaged_modules);
    return test_finish();
}
