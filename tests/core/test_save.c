/* Persistent save data: size policy, confirmation, and the host interface. */

#include "test_util.h"

typedef struct policy {
    bool allow;
    int calls;
    size_t requested;
    size_t current;
    fes_console_t* console;
    fes_status_t reentry;
} policy_t;

static bool on_resize(size_t requested_bytes, size_t current_bytes, void* user_data) {
    policy_t* policy = (policy_t*)user_data;
    ++policy->calls;
    policy->requested = requested_bytes;
    policy->current = current_bytes;
    if (policy->console != NULL) {
        /* Calling back into the console is refused instead of corrupting it. */
        policy->reentry = fes_reset(policy->console);
        CHECK_INT(fes_step_frame(policy->console), FES_ERR_BAD_CONTEXT);
        CHECK_INT(fes_load_cartridge(policy->console, "", 0U), FES_ERR_BAD_CONTEXT);
        uint8_t byte = 0U;
        CHECK_INT(fes_state_save(policy->console, &byte, 1U, NULL), FES_ERR_BAD_CONTEXT);
        CHECK_INT(fes_state_load(policy->console, &byte, 1U), FES_ERR_BAD_CONTEXT);
        CHECK_INT(fes_save_import(policy->console, &byte, 1U), FES_ERR_BAD_CONTEXT);
        fes_unload_cartridge(policy->console);
    }
    return policy->allow;
}

static fes_console_t* save_console(bool dev_mode, policy_t* policy) {
    fes_config_t config;
    memset(&config, 0, sizeof(config));
    config.dev_mode = dev_mode;
    if (policy != NULL) {
        config.callbacks.on_save_resize_request = on_resize;
        config.callbacks.user_data = policy;
    }
    fes_console_t* console;
    REQUIRE(fes_create(&config, &console) == FES_OK);
    return console;
}

/* Runs fes_save_write(offset, 0, 1) for each offset; returns the statuses. */
static fes_console_t* write_at(
    bool dev_mode,
    policy_t* policy,
    const int32_t* offsets,
    size_t count,
    int32_t* statuses
) {
    wb_t b;
    wb_init(&b);
    wb_empty(&b, "fes_init");
    wb_data(&b, 0U, "\x5A", 1U);
    (void)wb_func(&b, "fes_update", "()");
    uint32_t slots[8];
    for (size_t i = 0U; i < count; ++i) {
        slots[i] = API(&b, "fes_save_write", offsets[i], 0, 1);
    }
    wb_end(&b);
    fes_console_t* console = save_console(dev_mode, policy);
    console_load(console, &b);
    if (policy != NULL && policy->calls < 0) {
        policy->calls = 0;
        policy->console = console;
    }
    console_step(console, 1U);
    for (size_t i = 0U; i < count; ++i) {
        statuses[i] = result(console, slots[i]);
    }
    return console;
}

static void test_basic(void) {
    wb_t b;
    wb_init(&b);
    wb_custom(&b, "fes.meta", "{\"schema\":1,\"save_bytes\":100}", 29U);
    wb_data(&b, 16U, "0123456789", 10U);
    wb_data(&b, 32U, "..........", 10U);
    (void)wb_func(&b, "fes_init", "()");
    const uint32_t initial = API0(&b, "fes_save_get_size");
    const uint32_t boot_read = API(&b, "fes_save_read", 0, 64, 4);
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    wb_if_frame(&b, 0);
    const uint32_t write = API(&b, "fes_save_write", 95, 16, 10);
    const uint32_t size = API0(&b, "fes_save_get_size");
    const uint32_t read = API(&b, "fes_save_read", 100, 32, 10); /* Only 5 are left. */
    const uint32_t past = API(&b, "fes_save_read", 105, 32, 10);
    const uint32_t far_past = API(&b, "fes_save_read", INT32_MAX, 32, 10);
    const uint32_t negative_read = API(&b, "fes_save_read", -1, 32, 10);
    const uint32_t negative_write = API(&b, "fes_save_write", -1, 32, 10);
    const uint32_t nothing = API(&b, "fes_save_write", 5000, 32, 0);
    const uint32_t commit = API0(&b, "fes_save_commit");
    wb_end(&b);
    wb_end(&b);
    bytes_t module = wb_build(&b);
    wb_free(&b);

    fes_console_t* console = save_console(false, NULL);
    CHECK_INT(fes_load_cartridge(console, module.data, module.size), FES_OK);
    CHECK_INT(result(console, initial), 100);
    CHECK_INT(result(console, boot_read), 4);
    CHECK(!fes_save_is_dirty(console));
    console_step(console, 1U);
    CHECK_INT(result(console, write), FES_OK);
    CHECK_INT(result(console, size), 105);
    CHECK_INT(result(console, read), 5);
    CHECK_INT(result(console, past), 0);
    CHECK_INT(result(console, far_past), 0);
    CHECK_INT(result(console, negative_read), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(result(console, negative_write), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(result(console, nothing), FES_OK);
    CHECK_INT(result(console, commit), FES_OK);
    char text[11] = "";
    CHECK(fes_debug_read_memory(console, 32U, text, 10U));
    CHECK(strcmp(text, "56789.....") == 0);

    CHECK(fes_save_is_dirty(console));
    fes_save_clear_dirty(console);
    CHECK(!fes_save_is_dirty(console));
    CHECK(fes_save_take_commit_request(console));
    CHECK(!fes_save_take_commit_request(console));

    /* Reset keeps the save data. */
    size_t save_size = 0U;
    CHECK_INT(fes_reset(console), FES_OK);
    const uint8_t* save = fes_save_data(console, &save_size);
    CHECK_INT(save_size, 105);
    CHECK(memcmp(save + 95, "0123456789", 10U) == 0);

    /* Restoring at load time: fes_init() sees it. The console's own buffer may be the source. */
    CHECK_INT(
        fes_load_cartridge_with_save(console, module.data, module.size, save, save_size), FES_OK
    );
    CHECK_INT(result(console, initial), 105);
    CHECK(memcmp(fes_save_data(console, NULL) + 95, "0123456789", 10U) == 0);
    /* Without one, a new session starts from scratch. */
    CHECK_INT(fes_load_cartridge(console, module.data, module.size), FES_OK);
    save = fes_save_data(console, &save_size);
    CHECK_INT(save_size, 100);
    CHECK_INT(save[95], 0);

    /* Importing something shorter leaves no old bytes behind. */
    CHECK_INT(fes_save_import(console, "abc", 3U), FES_OK);
    save = fes_save_data(console, &save_size);
    CHECK_INT(save_size, 3);
    CHECK(memcmp(save, "abc\0", 4U) == 0);
    CHECK_INT(fes_save_import(console, NULL, 1U), FES_ERR_INVALID_ARG);
    fes_destroy(console);
    bytes_free(&module);
}

static void test_limits(void) {
    static const int32_t offsets[] = {65535, 65536, 1048575, 1048576, INT32_MAX};
    int32_t statuses[5];

    /* Without a callback, 64 KiB is the end. */
    fes_console_t* console = write_at(false, NULL, offsets, 5U, statuses);
    CHECK_INT(statuses[0], FES_OK);
    for (size_t i = 1U; i < 5U; ++i) {
        CHECK_INT(statuses[i], FES_ERR_LIMIT);
    }
    size_t size;
    const uint8_t* fixed = fes_save_data(console, &size);
    CHECK_INT(size, 65536);
    CHECK_INT(fixed[65535], 0x5A);
    /* The host may import up to 1 MiB, but not more. */
    uint8_t* big = (uint8_t*)calloc(1U, FES_SAVE_CONFIRM_BYTES + 1U);
    REQUIRE(big != NULL);
    CHECK_INT(fes_save_import(console, big, FES_SAVE_CONFIRM_BYTES + 1U), FES_ERR_LIMIT);
    CHECK_INT(fes_save_data(console, &size)[65535], 0x5A);
    CHECK_INT(fes_save_import(console, big, FES_SAVE_CONFIRM_BYTES), FES_OK);
    free(big);
    fes_destroy(console);

    /* Allowed up to 1 MiB. Every growth asks for its exact size. */
    policy_t allow = {.allow = true};
    console = write_at(false, &allow, offsets, 5U, statuses);
    CHECK_INT(statuses[1], FES_OK);
    CHECK_INT(statuses[2], FES_OK);
    CHECK_INT(statuses[3], FES_ERR_LIMIT);
    CHECK_INT(statuses[4], FES_ERR_LIMIT);
    CHECK_INT(allow.calls, 2);
    CHECK_INT(allow.requested, 1048576);
    CHECK_INT(allow.current, 65537);
    console_step(console, 1U); /* No further questions within the granted size. */
    CHECK_INT(allow.calls, 2);
    fes_destroy(console);

    /* Denied: the data stays as it was. */
    policy_t deny = {.allow = false};
    console = write_at(false, &deny, offsets, 3U, statuses);
    CHECK_INT(statuses[0], FES_OK);
    CHECK_INT(statuses[1], FES_ERR_DENIED);
    CHECK_INT(statuses[2], FES_ERR_DENIED);
    CHECK_INT(deny.calls, 1); /* One refusal is final. */
    (void)fes_save_data(console, &size);
    CHECK_INT(size, 65536);
    deny.allow = true;
    CHECK_INT(fes_reset(console), FES_OK);
    console_step(console, 1U);
    CHECK_INT(deny.calls, 1);
    CHECK_INT(result(console, 1U), FES_ERR_DENIED);
    wb_t b;
    wb_init(&b);
    wb_empty(&b, "fes_init");
    (void)wb_func(&b, "fes_update", "()");
    const uint32_t retry = API(&b, "fes_save_write", 65536, 0, 1);
    wb_end(&b);
    console_load(console, &b);
    console_step(console, 1U);
    CHECK_INT(deny.calls, 2);
    CHECK_INT(result(console, retry), FES_OK);
    fes_destroy(console);

    /* Developer mode does not ask. */
    policy_t dev = {.allow = false};
    console = write_at(true, &dev, offsets, 4U, statuses);
    for (size_t i = 0U; i < 4U; ++i) {
        CHECK_INT(statuses[i], FES_OK);
    }
    CHECK_INT(dev.calls, 0);
    CHECK_INT(fes_save_data(console, &size)[1048576], 0x5A);
    CHECK_INT(size, 1048577);
    fes_destroy(console);
}

static void test_reentrancy(void) {
    static const int32_t offset = 65536;
    int32_t status;
    policy_t policy = {.allow = true, .calls = -1};
    fes_console_t* console = write_at(false, &policy, &offset, 1U, &status);
    CHECK_INT(status, FES_OK);
    CHECK_INT(policy.calls, 1);
    CHECK_INT(policy.reentry, FES_ERR_BAD_CONTEXT);
    CHECK(fes_get_cart_info(console) != NULL);
    fes_destroy(console);
}

/* Metadata can ask for a size as well, under the same policy. */
static void test_meta_size(void) {
    static const struct {
        uint32_t save_bytes;
        bool allow;
        int calls;
        size_t size;
    } cases[] = {
        {65536U, false, 0, 65536U},
        {65537U, false, 1, 0U},
        {65537U, true, 1, 65537U},
        {1048577U, true, 0, 0U},
        {4294967295U, true, 0, 0U},
    };
    for (size_t i = 0U; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        wb_t b;
        wb_init(&b);
        wb_empty(&b, "fes_init");
        wb_empty(&b, "fes_update");
        char meta[64];
        const int length =
            snprintf(meta, sizeof(meta), "{\"schema\":1,\"save_bytes\":%u}", cases[i].save_bytes);
        wb_custom(&b, "fes.meta", meta, (size_t)length);
        policy_t policy = {.allow = cases[i].allow};
        fes_console_t* console = save_console(false, &policy);
        console_load(console, &b);
        size_t size;
        (void)fes_save_data(console, &size);
        CHECK_INT(policy.calls, cases[i].calls);
        CHECK_INT(size, cases[i].size);
        fes_destroy(console);
    }
}

/* Save data that cannot be used is refused while the old cartridge is still there. */
static void test_unusable_save(void) {
    static const int32_t offset = 70000;
    int32_t status;
    fes_console_t* console = write_at(true, NULL, &offset, 1U, &status);
    wb_t b;
    wb_init(&b);
    wb_empty(&b, "fes_init");
    wb_empty(&b, "fes_update");
    static const char meta[] = "{\"schema\":1,\"save_bytes\":4294967295}";
    wb_custom(&b, "fes.meta", meta, sizeof(meta) - 1U);
    bytes_t module = wb_build(&b);
    wb_free(&b);
    /* The size is checked before the data is read. */
    CHECK_INT(
        fes_load_cartridge_with_save(
            console, module.data, module.size, "", (size_t)INT32_MAX + 1U
        ),
        FES_ERR_LIMIT
    );
    size_t size;
    CHECK_INT(fes_save_data(console, &size)[offset], 0x5A);
    CHECK_INT(size, offset + 1);
    CHECK_INT(fes_get_frame_count(console), 1);
    /* An excessive wish in the metadata is not an error. */
    CHECK_INT(fes_load_cartridge(console, module.data, module.size), FES_OK);
    CHECK_INT(fes_save_data(console, &size)[offset], 0);
    CHECK_INT(size, 0);
    fes_destroy(console);
    bytes_free(&module);
}

int main(void) {
    RUN(test_basic);
    RUN(test_limits);
    RUN(test_reentrancy);
    RUN(test_meta_size);
    RUN(test_unusable_save);
    return test_finish();
}
