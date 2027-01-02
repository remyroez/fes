/* Save states: fixed size, exact determinism, and loads that succeed completely or not at all. */

#include "internal.h"
#include "test_util.h"

/* Offset of the video section: header, frame count, PRNG, and three times two buttons. */
#define FES_STATE_VIDEO (96U + 8U + 8U + 6U)
/* In it: scroll, 8 splits of 6 bytes, watched lines, sprite 0 flag, bank count, 8 slots, and banks. */
#define FES_STATE_SPLITS (FES_STATE_VIDEO + 4U)
#define FES_STATE_WATCH_SPRITE0 (FES_STATE_SPLITS + 48U + 30U)
#define FES_STATE_SLOTS (FES_STATE_WATCH_SPRITE0 + 1U + 4U)
#define FES_STATE_CHR (FES_STATE_SLOTS + 32U)

/* Offsets in the MOJO-8 section, from its docs/state-spec.md. */
#define MOJO_CRC 20U
#define MOJO_SCROLL_X 76U
#define MOJO_SPRITE_OFFSET_X 84U
#define MOJO_MIRRORING 92U
#define MOJO_BACKDROP 94U
#define MOJO_MASK 97U
#define MOJO_PATTERNS 103U
#define MOJO_TILES (MOJO_PATTERNS + 2U * 256U * 64U)
#define MOJO_ATTRIBUTES (MOJO_TILES + 2U * 960U * 2U)
#define MOJO_SPRITES (MOJO_ATTRIBUTES + 2U * 240U + 2U * 16U)

/*
 * Touches every part of the state without a WebAssembly toolchain: globals, growing memory, PRNG,
 * CHR, sprites, splits, callbacks, all sound sources, and dropped data segments.
 */
static bytes_t builder_cart(int32_t tag) {
    static const uint8_t bgm[] = {
        'F', 'B', 'G', 'M', 1U, 0U, 1U, 0U, 12U, 0U, 0U, 0U, 0x05U, 0U, 0U, 0U, 24U, 0U, 0U, 0U,
        29U, 0U, 0U, 0U, 0x82U, 7U, 60U, 67U, 0x80U, 0x82U, 5U, 48U, 0x81U, 0x80U,
    };
    static const uint8_t sfx[] = {
        'F', 'S', 'F', 'X', 1U, 0U, 1U, 0U, 12U, 0U, 0U, 0U, 0x09U, 0U, 0U, 0U, 24U, 0U, 0U, 0U,
        30U, 0U, 0U, 0U, 0x83U, 0x02U, 0x82U, 9U, 80U, 0x80U, 0x82U, 4U, 3U, 0x80U,
    };
    wb_t b;
    wb_init(&b);
    b.global_count = 2U;
    b.table_elements = 3U;
    uint8_t noise[2048];
    uint32_t random = 7U + (uint32_t)tag;
    for (size_t i = 0U; i < sizeof(noise); ++i) {
        noise[i] = (uint8_t)test_random(&random);
    }
    wb_data(&b, 0x1000U, noise, sizeof(noise));
    wb_data(&b, 0x2000U, bgm, sizeof(bgm));
    wb_data(&b, 0x2100U, sfx, sizeof(sfx));

    (void)wb_func(&b, "fes_init", "()");
    (void)API(&b, "fes_chr_load_bank_2bpp", 0, 0x1000, 2048);
    (void)API(&b, "fes_bg_write_tiles", 0, 0x1000, 960);
    (void)API(&b, "fes_bg_write_tiles", 1, 0x1200, 960);
    (void)API(&b, "fes_pal_set_bg", 0, 1, 2, 3);
    (void)API(&b, "fes_pal_set_obj", 1, 17, 34, 51);
    (void)API(&b, "fes_apu_dmc_write", 0, 0x1000, 2048);
    (void)API(&b, "fes_bgm_load", 0x2000, (int)sizeof(bgm));
    (void)API(&b, "fes_sfx_load_bank", 0x2100, (int)sizeof(sfx));
    (void)API(&b, "fes_bgm_play", 0, 1);
    (void)API(&b, "fes_raster_watch_scanline", 90, 1);
    (void)API(&b, "fes_raster_watch_sprite0", 1);
    (void)API(&b, "fes_raster_set_split", 2, 150, 300, 40);
    wb_end(&b);

    (void)wb_func(&b, "fes_update", "()");
    /* global 0 += rand | 1; the scroll, a sprite, and a palette follow it. */
    wb_global_get(&b, 0U);
    wb_call(&b, "fes_rand_u32");
    wb_op(&b, 0x6AU);
    wb_global_set(&b, 0U);
    wb_global_get(&b, 0U);
    wb_const(&b, 16);
    wb_op(&b, 0x75U); /* i32.shr_s */
    wb_global_get(&b, 0U);
    wb_const(&b, 20);
    wb_op(&b, 0x75U);
    wb_call(&b, "fes_bg_set_scroll");
    wb_op(&b, WB_DROP);
    wb_const(&b, 0);
    for (int i = 0; i < 2; ++i) { /* x, y */
        wb_call(&b, "fes_rand_u32");
        wb_const(&b, 127);
        wb_op(&b, 0x71U); /* i32.and */
    }
    wb_const(&b, 5);
    wb_const(&b, 1);
    wb_const(&b, 0);
    wb_call(&b, "fes_spr_set");
    wb_op(&b, WB_DROP);
    for (int frame = 5; frame < 60; frame += 9) {
        wb_if_frame(&b, frame);
        wb_const(&b, 0x3000 + 4 * frame);
        wb_const(&b, 1);
        wb_op(&b, 0x40U); /* memory.grow */
        wb_op(&b, 0U);
        wb_store(&b);
        wb_increment(&b, 0x10000U + 100U * (uint32_t)frame); /* In the first new page. */
        (void)API(&b, "fes_sfx_play", 0, frame);
        (void)API(&b, "fes_apu_dmc_play", 100 + frame, 0, 900, 2);
        (void)API(&b, "fes_chr_map_1k", 1, frame % 7);
        (void)API(&b, "fes_apu_pulse", 1, 300 + frame, 1, 0x45, 0x19B, 0x320);
        wb_end(&b);
    }
    wb_end(&b);

    (void)wb_func(&b, "fes_on_scanline", "(i)");
    wb_increment(&b, 0x3100U);
    wb_const(&b, 0x3100);
    wb_load(&b);
    wb_const(&b, 63);
    wb_op(&b, 0x71U);
    wb_call(&b, "fes_pal_set_backdrop");
    wb_op(&b, WB_DROP);
    wb_end(&b);
    (void)wb_func(&b, "fes_on_sprite0_hit", "(ii)");
    wb_global_get(&b, 1U);
    wb_local_get(&b, 0U);
    wb_op(&b, 0x6AU);
    wb_global_set(&b, 1U);
    wb_end(&b);
    (void)wb_func(&b, "fes_on_dmc_finish", "()");
    (void)API(&b, "fes_apu_dmc_play", 300, 100, 50, 0);
    wb_end(&b);
    bytes_t module = wb_build(&b);
    wb_free(&b);
    return module;
}

static fes_console_t* load(const bytes_t* module, bool dev_mode) {
    fes_console_t* console = console_new(dev_mode);
    if (fes_load_cartridge(console, module->data, module->size) != FES_OK) {
        fprintf(stderr, "load failed: %s\n", fes_get_last_error(console));
        exit(1);
    }
    return console;
}

static bytes_t save_state(fes_console_t* console) {
    bytes_t state = {NULL, 0U, 0U};
    state.size = fes_state_size(console);
    state.capacity = state.size;
    state.data = (uint8_t*)malloc(state.size);
    REQUIRE(state.data != NULL);
    size_t written = 0U;
    CHECK_INT(fes_state_save(console, state.data, state.size, &written), FES_OK);
    CHECK_INT(written, state.size);
    return state;
}

static bool same_bytes(const bytes_t* a, const bytes_t* b) {
    return a->size == b->size && memcmp(a->data, b->data, a->size) == 0;
}

/* Inputs depend on the frame alone, so that a replay sees the same ones. */
static uint64_t step(fes_console_t* console) {
    const uint32_t frame = (uint32_t)fes_get_frame_count(console);
    CHECK_INT(fes_set_input(console, 0U, (uint8_t)(frame * 37U >> 3U)), FES_OK);
    CHECK_INT(fes_set_input(console, 1U, (uint8_t)(frame * 11U >> 2U)), FES_OK);
    console_step(console, 1U);
    return hash_output(console);
}

static void check_determinism(const bytes_t* module) {
    enum { FRAMES = 200, INTERVAL = 23 };
    static uint64_t hashes[FRAMES];
    bytes_t states[FRAMES / INTERVAL + 1];
    size_t state_count = 0U;

    fes_console_t* console = load(module, false);
    const size_t size = fes_state_size(console);
    uint32_t changes = 0U;
    for (uint32_t i = 0U; i < FRAMES; ++i) {
        if (i % INTERVAL == 0U) {
            states[state_count++] = save_state(console);
        }
        hashes[i] = step(console);
        changes += i > 0U && hashes[i] != hashes[i - 1U] ? 1U : 0U;
        CHECK_INT(fes_state_size(console), size);
    }
    CHECK(changes > FRAMES / 2U); /* The cartridge must actually do something. */
    bytes_t last = save_state(console);

    /* Rewind to every state, latest first, in the same console and in a new one. */
    fes_console_t* other = load(module, false);
    fes_console_t* consoles[2] = {console, other};
    for (size_t s = state_count; s-- > 0U;) {
        for (size_t c = 0U; c < 2U; ++c) {
            CHECK_INT(fes_state_load(consoles[c], states[s].data, states[s].size), FES_OK);
            bytes_t again = save_state(consoles[c]);
            CHECK(same_bytes(&again, &states[s]));
            bytes_free(&again);
            uint32_t differences = 0U;
            for (uint32_t i = (uint32_t)s * INTERVAL; i < FRAMES; ++i) {
                CHECK_INT(fes_get_frame_count(consoles[c]), i);
                differences += step(consoles[c]) != hashes[i] ? 1U : 0U;
            }
            CHECK_INT(differences, 0);
            again = save_state(consoles[c]);
            CHECK(same_bytes(&again, &last));
            bytes_free(&again);
        }
        bytes_free(&states[s]);
    }
    /* Power-on is deterministic, too. */
    CHECK_INT(fes_reset(console), FES_OK);
    uint32_t differences = 0U;
    for (uint32_t i = 0U; i < FRAMES; ++i) {
        differences += step(console) != hashes[i] ? 1U : 0U;
    }
    CHECK_INT(differences, 0);
    bytes_free(&last);
    fes_destroy(console);
    fes_destroy(other);
}

static void test_determinism(void) {
    bytes_t module = builder_cart(0);
    check_determinism(&module);
    bytes_free(&module);
}

static void test_memory_size(void) {
    bytes_t module = builder_cart(0);
    fes_console_t* console = load(&module, false);
    fes_debug_system_t system;
    bytes_t small = save_state(console);
    console_step(console, 60U);
    CHECK(fes_debug_get_system(console, &system));
    CHECK_INT(system.memory_pages, 8);
    CHECK_INT(peek(console, 0x10000U + 500U), 1);
    bytes_t large = save_state(console);

    CHECK_INT(fes_state_load(console, small.data, small.size), FES_OK);
    CHECK(fes_debug_get_system(console, &system));
    CHECK_INT(system.memory_pages, 1);
    uint8_t byte;
    CHECK(!fes_debug_read_memory(console, 0x10000U, &byte, 1U));
    console_step(console, 6U); /* The page that comes back is zeroed: the counter is 1 again. */
    CHECK_INT(peek(console, 0x10000U + 500U), 1);
    CHECK_INT(fes_state_load(console, large.data, large.size), FES_OK);
    CHECK(fes_debug_get_system(console, &system));
    CHECK_INT(system.memory_pages, 8);
    CHECK_INT(fes_get_frame_count(console), 60);
    bytes_free(&small);
    bytes_free(&large);
    bytes_free(&module);
    fes_destroy(console);
}

/* An empty span at the old end must work even when there are no pages. Keep the
 * return value on the operand stack until the guest has memory to store it in. */
static void test_memory_edges(void) {
    static const uint8_t zeros[FES_WASM_PAGE_BYTES] = {0};
    static const uint32_t initial[] = {0U, FES_WASM_MAX_PAGES - 1U};
    for (size_t i = 0U; i < 2U; ++i) {
        const uint32_t pages = initial[i];
        const int32_t end = (int32_t)(pages * FES_WASM_PAGE_BYTES);
        wb_t b;
        wb_init(&b);
        b.min_pages = pages;
        wb_empty(&b, "fes_init");
        (void)wb_func(&b, "fes_update", "()");
        wb_const(&b, 0);
        wb_const(&b, 0);
        wb_const(&b, end);
        wb_const(&b, 0);
        wb_call(&b, "fes_save_write");
        wb_const(&b, 4);
        wb_const(&b, 1);
        wb_op(&b, 0x40U); /* memory.grow */
        wb_op(&b, 0U);
        wb_store(&b); /* old page count */
        wb_store(&b); /* status */
        wb_increment(&b, (uint32_t)end + FES_WASM_PAGE_BYTES - 4U);
        wb_end(&b);
        fes_console_t* console = console_new(false);
        console_load(console, &b);
        bytes_t before = save_state(console);
        bytes_t grown = {0};
        for (int pass = 0; pass < 2; ++pass) {
            uint8_t byte = 0U;
            CHECK(fes_debug_read_memory(console, (uint32_t)end, &byte, 0U));
            CHECK(!fes_debug_read_memory(console, (uint32_t)end + 1U, &byte, 0U));
            CHECK(!fes_debug_read_memory(console, (uint32_t)end, &byte, 1U));
            bytes_t again = save_state(console);
            CHECK(same_bytes(&again, &before));
            REQUIRE(again.size >= FES_WASM_MAX_PAGES * FES_WASM_PAGE_BYTES);
            for (size_t k = 1U; k <= FES_WASM_MAX_PAGES - pages; ++k) {
                CHECK(memcmp(again.data + again.size - k * sizeof(zeros), zeros, sizeof(zeros)) == 0);
            }
            bytes_free(&again);
            console_step(console, 1U);
            CHECK_INT(peek(console, 0U), FES_OK);
            CHECK_INT(peek(console, 4U), pages);
            CHECK_INT(peek(console, (uint32_t)end + FES_WASM_PAGE_BYTES - 4U), 1);
            CHECK_INT(fes_state_size(console), before.size);
            if (pass == 0) {
                grown = save_state(console);
                CHECK_INT(fes_state_load(console, before.data, before.size), FES_OK);
            } else {
                again = save_state(console);
                CHECK(same_bytes(&again, &grown));
                bytes_free(&again);
            }
        }
        bytes_free(&before);
        bytes_free(&grown);
        fes_destroy(console);
    }
}

static void test_external_inputs(void) {
    wb_t b;
    wb_init(&b);
    wb_empty(&b, "fes_init");
    (void)wb_func(&b, "fes_update", "()");
    const uint32_t read = API(&b, "fes_save_read", 0, 0, 1);
    const uint32_t held = API(&b, "fes_btn_held", 0);
    const uint32_t pressed = API(&b, "fes_btn_pressed", 0);
    const uint32_t released = API(&b, "fes_btn_released", 0);
    wb_end(&b);
    fes_console_t* console = console_new(false);
    console_load(console, &b);
    CHECK_INT(fes_save_import(console, "A", 1U), FES_OK);
    CHECK_INT(fes_set_input(console, 0U, FES_BTN_A), FES_OK);
    console_step(console, 1U);
    bytes_t state = save_state(console);
    CHECK_INT(fes_save_import(console, "B", 1U), FES_OK);
    CHECK_INT(fes_set_input(console, 0U, FES_BTN_B), FES_OK);
    console_step(console, 1U);
    CHECK_INT(fes_state_load(console, state.data, state.size), FES_OK);
    CHECK_INT(peek(console, 0U), 'A'); /* Guest RAM rewinds, SRAM and pending input do not. */
    console_step(console, 1U);
    CHECK_INT(result(console, read), 1);
    CHECK_INT(peek(console, 0U), 'B');
    CHECK_INT(result(console, held), FES_BTN_B);
    CHECK_INT(result(console, pressed), FES_BTN_B);
    CHECK_INT(result(console, released), FES_BTN_A);
    bytes_free(&state);
    fes_destroy(console);
}

static void put_crc(bytes_t* state) {
    memset(state->data + 56U, 0, 4U);
    const uint32_t crc = fes_crc32(0U, state->data, state->size);
    for (uint32_t i = 0U; i < 4U; ++i) {
        state->data[56U + i] = (uint8_t)(crc >> (8U * i));
    }
}

static size_t section_size(const bytes_t* state, size_t index) {
    fes_reader_t reader = {state->data, state->size, 64U + 8U * index, true};
    const uint64_t size = fes_get_u64(&reader);
    REQUIRE(reader.ok && size <= state->size);
    return (size_t)size;
}

/* After a change in the MOJO-8 section, which has a CRC of its own. */
static void put_mojo_crc(bytes_t* state) {
    uint8_t* mojo = state->data + 96U + section_size(state, 0U);
    const size_t rest = MOJO_CRC + 4U;
    uint32_t crc = fes_crc32(0U, mojo, MOJO_CRC);
    crc = fes_crc32(crc, mojo + rest, section_size(state, 1U) - rest);
    fes_writer_t w = {mojo, MOJO_CRC};
    fes_put_u32(&w, crc);
    put_crc(state);
}

/* Loading `state` must fail with `status` and change nothing. */
static void expect_refused(
    fes_console_t* console,
    const uint8_t* data,
    size_t size,
    fes_status_t status,
    const bytes_t* before
) {
    CHECK_INT(fes_state_load(console, data, size), status);
    CHECK(fes_get_last_error(console)[0] != '\0');
    bytes_t after = save_state(console);
    CHECK(same_bytes(&after, before));
    bytes_free(&after);
}

static void test_refused_states(void) {
    bytes_t module = builder_cart(0);
    bytes_t other_module = builder_cart(1);
    fes_console_t* console = load(&module, false);
    fes_console_t* twin = load(&module, false);
    fes_console_t* other = load(&other_module, false);
    console_step(console, 20U);
    bytes_t state = save_state(console);
    console_step(console, 15U);
    console_step(twin, 35U);
    bytes_t before = save_state(console);

    CHECK_INT(fes_state_load(console, NULL, 0U), FES_ERR_INVALID_ARG);
    expect_refused(console, state.data, 0U, FES_ERR_BAD_FORMAT, &before);
    expect_refused(console, state.data, 95U, FES_ERR_BAD_FORMAT, &before);
    expect_refused(console, state.data, state.size - 1U, FES_ERR_BAD_FORMAT, &before);
    expect_refused(console, module.data, module.size, FES_ERR_BAD_FORMAT, &before);
    bytes_t foreign = save_state(other);
    expect_refused(console, foreign.data, foreign.size, FES_ERR_MISMATCH, &before);
    bytes_free(&foreign);

    /* Single damaged bytes: all of the header, and samples of the rest. */
    for (size_t at = 0U; at < state.size; at += at < 200U ? 1U : 40009U) {
        state.data[at] ^= 0x01U;
        const fes_status_t status = fes_state_load(console, state.data, state.size);
        CHECK(status == FES_ERR_BAD_FORMAT || (at >= 8U && at < 12U && status == FES_ERR_UNSUPPORTED));
        state.data[at] ^= 0x01U;
    }
    bytes_t after = save_state(console);
    CHECK(same_bytes(&after, &before));
    bytes_free(&after);

    /* Well-formed envelopes around impossible contents. */
    static const struct {
        size_t offset;
        uint8_t value;
    } damages[] = {
        {16U, 0xFFU},                          /* total size */
        {60U, 1U},                             /* reserved */
        {64U, 0U},                             /* core size */
        {FES_STATE_VIDEO + 1U, 2U},            /* scroll x: 512 or more */
        {FES_STATE_VIDEO + 3U, 2U},            /* scroll y */
        {FES_STATE_SPLITS, 2U},                /* split 0: active */
        {FES_STATE_SPLITS + 1U, 240U},         /* its scanline */
        {FES_STATE_SPLITS + 3U, 2U},           /* its scroll */
        {FES_STATE_WATCH_SPRITE0, 2U},
        {FES_STATE_WATCH_SPRITE0 + 1U, 1U},    /* bank count: 257 */
        {FES_STATE_SLOTS + 1U, 1U},            /* slot 0: bank 256 or more */
    };
    for (size_t i = 0U; i < sizeof(damages) / sizeof(damages[0]); ++i) {
        const uint8_t old = state.data[damages[i].offset];
        state.data[damages[i].offset] = damages[i].value;
        put_crc(&state);
        expect_refused(console, state.data, state.size, FES_ERR_BAD_FORMAT, &before);
        state.data[damages[i].offset] = old;
    }
    /* MOJO-8 alone knows the rest of the PPU, so its section must be checked just as well. */
    const size_t mojo = 96U + section_size(&state, 0U);
    static const struct {
        size_t offset;
        uint8_t value;
    } mojo_damages[] = {
        {0U, 'X'},                      /* magic */
        {24U, 1U},                      /* screen width */
        {MOJO_MIRRORING, 3U},           /* four-screen: needs four nametables */
        {MOJO_BACKDROP, 64U},
        {MOJO_MASK, 2U},
        {MOJO_PATTERNS, 4U},            /* a color above 3 */
        {MOJO_TILES + 1U, 1U},          /* tile 256 or more */
        {MOJO_ATTRIBUTES, 4U},          /* palette */
        {MOJO_SPRITES + 5U, 1U},        /* tile 256 or more */
        {MOJO_SPRITES + 6U, 4U},        /* palette */
        {MOJO_SPRITES + 7U, 8U},        /* flags */
    };
    for (size_t i = 0U; i < sizeof(mojo_damages) / sizeof(mojo_damages[0]); ++i) {
        const uint8_t old = state.data[mojo + mojo_damages[i].offset];
        state.data[mojo + mojo_damages[i].offset] = mojo_damages[i].value;
        put_mojo_crc(&state);
        expect_refused(
            console, state.data, state.size,
            mojo_damages[i].offset == 24U ? FES_ERR_MISMATCH : FES_ERR_BAD_FORMAT, &before
        );
        state.data[mojo + mojo_damages[i].offset] = old;
    }
    put_mojo_crc(&state);
    /* The refusals had no hidden effect: both consoles still agree on what comes next. */
    for (uint32_t i = 0U; i < 30U; ++i) {
        console_step(console, 1U);
        console_step(twin, 1U);
        CHECK(hash_output(console) == hash_output(twin));
    }

    /* Trailing bytes are allowed, as front ends round sizes up. */
    put_crc(&state);
    bytes_u8(&state, 0xAAU);
    CHECK_INT(fes_state_load(console, state.data, state.size), FES_OK);
    CHECK_INT(fes_get_frame_count(console), 20);
    size_t written;
    CHECK_INT(
        fes_state_save(console, state.data, fes_state_size(console) - 1U, &written),
        FES_ERR_BUFFER_TOO_SMALL
    );
    fes_unload_cartridge(console);
    CHECK_INT(fes_state_size(console), 0);
    CHECK_INT(
        fes_state_save(console, state.data, state.size, &written), FES_ERR_NO_CARTRIDGE
    );
    CHECK_INT(fes_state_load(console, state.data, state.size), FES_ERR_NO_CARTRIDGE);

    bytes_free(&state);
    bytes_free(&before);
    bytes_free(&module);
    bytes_free(&other_module);
    fes_destroy(console);
    fes_destroy(twin);
    fes_destroy(other);
}

/*
 * Hostile states with a correct CRC: each is refused without a trace or loads into a console that
 * keeps working. The sanitizers check the rest.
 */
static void test_hostile_states(void) {
    bytes_t module = builder_cart(0);
    fes_console_t* console = load(&module, false);
    console_step(console, 24U);
    bytes_t good = save_state(console);
    bytes_t bad = {NULL, 0U, 0U};
    bytes_add(&bad, good.data, good.size);
    /* The interesting parts: everything but the bulk of CHR, sound banks, and linear memory. */
    uint64_t sizes[3];
    for (size_t i = 0U; i < 3U; ++i) {
        sizes[i] = 0U;
        for (size_t j = 0U; j < 8U; ++j) {
            sizes[i] |= (uint64_t)good.data[64U + 8U * i + j] << (8U * j);
        }
    }
    const size_t core_end = 96U + (size_t)sizes[0];
    const size_t mojo_end = core_end + (size_t)sizes[1];
    const struct {
        size_t begin;
        size_t end;
    } ranges[] = {
        {64U, 96U},
        {96U, FES_STATE_CHR + 100U}, /* Registers. */
        {core_end - 4096U - 1500U, core_end - 4096U}, /* Sound driver. */
        {core_end, core_end + 400U},
        {mojo_end - 6000U, mojo_end},
        {mojo_end, mojo_end + 80U}, /* Page counts, globals, table. */
    };
    uint32_t random = 0xBADC0DEU;
    int accepted = 0;
    enum { ROUNDS = 400 };
    for (int i = 0; i < ROUNDS; ++i) {
        const size_t r = test_random(&random) % (sizeof(ranges) / sizeof(ranges[0]));
        const size_t at = ranges[r].begin + test_random(&random) % (ranges[r].end - ranges[r].begin);
        bad.data[at] = (uint8_t)test_random(&random);
        if (at >= core_end && at < mojo_end && (at < core_end + MOJO_CRC || at >= core_end + 24U)) {
            put_mojo_crc(&bad); /* Get past the first check of MOJO-8. */
        } else {
            put_crc(&bad);
        }
        if (fes_state_load(console, bad.data, bad.size) == FES_OK) {
            ++accepted;
            for (int frame = 0; frame < 2 && fes_step_frame(console) == FES_OK; ++frame) {
            }
        } else {
            CHECK(!fes_is_faulted(console));
        }
        CHECK_INT(fes_state_load(console, good.data, good.size), FES_OK);
        bad.data[at] = good.data[at];
        memcpy(bad.data + core_end + MOJO_CRC, good.data + core_end + MOJO_CRC, 4U);
    }
    CHECK(accepted > 0 && accepted < ROUNDS);
    bytes_t after = save_state(console);
    CHECK(same_bytes(&after, &good));
    bytes_free(&after);
    bytes_free(&good);
    bytes_free(&bad);
    bytes_free(&module);
    fes_destroy(console);
}

static void test_crash_recovery(void) {
    wb_t b;
    wb_init(&b);
    wb_empty(&b, "fes_init");
    (void)wb_func(&b, "fes_update", "()");
    wb_increment(&b, 0U);
    wb_if_frame(&b, 5);
    wb_op(&b, WB_UNREACHABLE);
    wb_end(&b);
    wb_end(&b);
    fes_console_t* console = console_new(false);
    console_load(console, &b);
    console_step(console, 3U);
    bytes_t state = save_state(console);
    console_step(console, 2U);
    CHECK_INT(fes_step_frame(console), FES_ERR_TRAP);
    size_t written;
    CHECK_INT(fes_state_save(console, state.data, state.size, &written), FES_ERR_TRAP);
    CHECK_INT(fes_state_load(console, state.data, state.size), FES_OK);
    CHECK(!fes_is_faulted(console));
    console_step(console, 2U);
    CHECK_INT(peek(console, 0U), 5);
    CHECK_INT(fes_step_frame(console), FES_ERR_TRAP);
    bytes_free(&state);
    fes_destroy(console);
}

/* Developer mode may exceed the fixed size; normal mode must not accept the result. */
static void test_dev_mode(void) {
    wb_t b;
    wb_init(&b);
    wb_empty(&b, "fes_init");
    (void)wb_func(&b, "fes_update", "()");
    wb_if_frame(&b, 1);
    wb_const(&b, 0);
    wb_const(&b, 40);
    wb_op(&b, 0x40U);
    wb_op(&b, 0U);
    wb_store(&b);
    (void)API(&b, "fes_chr_map_1k", 0, 300);
    wb_end(&b);
    wb_end(&b);
    bytes_t module = wb_build(&b);
    wb_free(&b);
    fes_console_t* dev = load(&module, true);
    fes_console_t* normal = load(&module, false);
    console_step(dev, 1U);
    bytes_t small = save_state(dev);
    CHECK_INT(small.size, fes_state_size(normal));
    console_step(dev, 1U);
    bytes_t large = save_state(dev);
    CHECK_INT(large.size - small.size, 9 * 65536 + 45 * 1024);

    CHECK_INT(fes_state_load(normal, large.data, large.size), FES_ERR_BAD_FORMAT);
    CHECK_INT(fes_state_load(normal, small.data, small.size), FES_OK);
    CHECK_INT(fes_state_load(dev, small.data, small.size), FES_OK);
    CHECK_INT(fes_state_size(dev), small.size);
    CHECK_INT(fes_state_load(dev, large.data, large.size), FES_OK);
    bytes_t again = save_state(dev);
    CHECK(same_bytes(&again, &large));
    bytes_free(&again);
    bytes_free(&small);
    bytes_free(&large);
    bytes_free(&module);
    fes_destroy(dev);
    fes_destroy(normal);
}

/* Inserts `count` zero bytes at `at` in the core section. */
static void insert_core_zeros(bytes_t* state, size_t at, size_t count) {
    static const uint8_t zeros[4096] = {0U};
    REQUIRE(count <= sizeof(zeros));
    const uint64_t core_size = section_size(state, 0U) + count;
    const size_t tail = state->size - at;
    bytes_add(state, zeros, count);
    memmove(state->data + at + count, state->data + at, tail);
    memset(state->data + at, 0, count);
    fes_writer_t header = {state->data, 16U};
    fes_put_u64(&header, state->size);
    header.pos = 64U;
    fes_put_u64(&header, core_size);
}

static void put_version(bytes_t* state, uint32_t version) {
    fes_writer_t header = {state->data, 8U};
    fes_put_u32(&header, version);
    put_crc(state);
}

/*
 * Version 1 also held copies of the PPU registers, nametables, OAM, and DMC level. Zeros are valid
 * values for all of them.
 */
static void test_version_1(void) {
    bytes_t module = builder_cart(0);
    fes_console_t* console = load(&module, false);
    console_step(console, 12U);
    bytes_t state = save_state(console);
    CHECK_INT(state.data[8], 2);
    bytes_t old = {NULL, 0U, 0U};
    bytes_add(&old, state.data, state.size);
    insert_core_zeros(&old, FES_STATE_VIDEO, 1U + 32U + 6U); /* Registers and palettes. */
    insert_core_zeros(&old, FES_STATE_VIDEO + 39U + 4U, 2U * 960U + 2U * 240U + 64U * 7U);
    insert_core_zeros(&old, 96U + section_size(&old, 0U) - FES_DMC_MEMORY_BYTES, 1U);
    CHECK_INT(old.size - state.size, 2888);
    console_step(console, 5U);
    bytes_t before = save_state(console);
    put_version(&old, 1U);
    expect_refused(console, old.data, old.size, FES_ERR_UNSUPPORTED, &before);
    old.data[old.size - 1U] ^= 1U; /* The version counts first, even if the rest is damaged. */
    expect_refused(console, old.data, old.size, FES_ERR_UNSUPPORTED, &before);
    old.data[old.size - 1U] ^= 1U;
    put_version(&old, 2U); /* The layout does not pass for a new one. */
    expect_refused(console, old.data, old.size, FES_ERR_BAD_FORMAT, &before);
    static const uint32_t versions[] = {0U, 1U, 3U, UINT32_MAX};
    for (size_t i = 0U; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        put_version(&state, versions[i]);
        expect_refused(console, state.data, state.size, FES_ERR_UNSUPPORTED, &before);
    }
    put_version(&state, 2U);
    CHECK_INT(fes_state_load(console, state.data, state.size), FES_OK);
    CHECK_INT(fes_get_frame_count(console), 12);
    bytes_free(&state);
    bytes_free(&old);
    bytes_free(&before);
    bytes_free(&module);
    fes_destroy(console);
}

/* The debugger's whole view of the PPU and APU. */
typedef struct view {
    fes_debug_video_t video;
    fes_debug_audio_t audio;
    uint8_t tables[FES_PATTERN_TABLE_COUNT][FES_PATTERN_TABLE_TILES * FES_TILE_PIXELS];
    uint8_t dmc[FES_DMC_MEMORY_BYTES];
} view_t;

static view_t* view_of(const fes_console_t* console) {
    view_t* view = (view_t*)calloc(1U, sizeof(*view));
    REQUIRE(view != NULL);
    CHECK(fes_debug_get_video(console, &view->video));
    CHECK(fes_debug_get_audio(console, &view->audio));
    for (uint32_t i = 0U; i < FES_PATTERN_TABLE_COUNT; ++i) {
        CHECK(fes_debug_get_pattern_table(console, i, view->tables[i]));
    }
    CHECK(fes_debug_get_dmc_memory(console, view->dmc));
    return view;
}

/* Everything the debugger shows comes back with a state: in the same console and in a new one. */
static void test_restored_view(void) {
    bytes_t module = builder_cart(0);
    fes_console_t* console = load(&module, false);
    fes_console_t* other = load(&module, false);
    int differences = 0;
    for (int i = 0; i < 8; ++i) {
        console_step(console, 7U);
        bytes_t state = save_state(console);
        view_t* saved = view_of(console);
        console_step(console, 6U);
        view_t* later = view_of(console);
        differences += memcmp(later, saved, sizeof(*saved)) != 0 ? 1 : 0;
        free(later);
        fes_console_t* consoles[2] = {console, other};
        for (size_t c = 0U; c < 2U; ++c) {
            CHECK_INT(fes_state_load(consoles[c], state.data, state.size), FES_OK);
            view_t* loaded = view_of(consoles[c]);
            /* The debug functions clear their output, so padding is equal, too. */
            CHECK(memcmp(&loaded->video, &saved->video, sizeof(saved->video)) == 0);
            CHECK(memcmp(&loaded->audio, &saved->audio, sizeof(saved->audio)) == 0);
            CHECK(memcmp(loaded->tables, saved->tables, sizeof(saved->tables)) == 0);
            CHECK(memcmp(loaded->dmc, saved->dmc, sizeof(saved->dmc)) == 0);
            free(loaded);
        }
        free(saved);
        bytes_free(&state);
    }
    CHECK_INT(differences, 8);
    bytes_free(&module);
    fes_destroy(console);
    fes_destroy(other);
}

static void check_tables_match_banks(const fes_console_t* console) {
    view_t* view = view_of(console);
    for (uint32_t slot = 0U; slot < FES_CHR_SLOT_COUNT; ++slot) {
        uint8_t bank[FES_CHR_BANK_BYTES];
        CHECK(fes_debug_get_chr_bank(console, view->video.chr_slots[slot], bank));
        for (uint32_t tile = 0U; tile < FES_CHR_BANK_TILES; ++tile) {
            uint8_t pixels[FES_TILE_PIXELS];
            fes_chr_unpack_tile(bank + tile * FES_TILE_BYTES, pixels);
            const uint8_t* actual =
                view->tables[slot / 4U] + (slot % 4U * 64U + tile) * FES_TILE_PIXELS;
            CHECK(memcmp(actual, pixels, sizeof(pixels)) == 0);
        }
    }
    free(view);
}

/*
 * Crafted states whose two halves disagree. What FES owns wins: the CHR banks, the base scroll, and
 * the sprite offset, which is always 0.
 */
static void test_contradictions(void) {
    bytes_t module = builder_cart(0);
    fes_console_t* console = load(&module, false);
    console_step(console, 24U);
    bytes_t good = save_state(console);
    bytes_t bad = {NULL, 0U, 0U};
    bytes_add(&bad, good.data, good.size);
    const size_t mojo = 96U + section_size(&good, 0U);

    /* Damage in the MOJO-8 half is repaired completely. */
    bad.data[mojo + MOJO_PATTERNS + 5U] ^= 3U;
    bad.data[mojo + MOJO_PATTERNS + 300U * 64U] ^= 1U;
    bad.data[mojo + MOJO_TILES - 1U] ^= 2U;
    bad.data[mojo + MOJO_SCROLL_X] ^= 0x55U;
    bad.data[mojo + MOJO_SCROLL_X + 3U] = 0x80U; /* Far outside of what FES writes. */
    bad.data[mojo + MOJO_SPRITE_OFFSET_X] = 9U;
    put_mojo_crc(&bad);
    console_step(console, 3U);
    CHECK_INT(fes_state_load(console, bad.data, bad.size), FES_OK);
    check_tables_match_banks(console);
    bytes_t again = save_state(console);
    CHECK(same_bytes(&again, &good));
    bytes_free(&again);

    /* Changes in the FES half reach MOJO-8: the first tile of slot 0's bank, slot 5, the scroll. */
    memcpy(bad.data, good.data, good.size);
    const uint32_t bank = bad.data[FES_STATE_SLOTS] + 256U * bad.data[FES_STATE_SLOTS + 1U];
    bad.data[FES_STATE_CHR + bank * FES_CHR_BANK_BYTES] ^= 0xFFU;
    bad.data[FES_STATE_SLOTS + 5U * 4U] = 1U;
    bad.data[FES_STATE_VIDEO] ^= 0x55U;
    put_crc(&bad);
    CHECK_INT(fes_state_load(console, bad.data, bad.size), FES_OK);
    check_tables_match_banks(console);
    again = save_state(console);
    CHECK_INT(again.data[mojo + MOJO_SCROLL_X], bad.data[FES_STATE_VIDEO]);
    CHECK(memcmp(again.data, bad.data, 56U) == 0 &&
          memcmp(again.data + 60U, bad.data + 60U, mojo - 60U) == 0);
    /* Now both halves agree, so the result survives another round trip. */
    CHECK_INT(fes_state_load(console, again.data, again.size), FES_OK);
    bytes_t twice = save_state(console);
    CHECK(same_bytes(&twice, &again));
    bytes_free(&twice);
    bytes_free(&again);
    bytes_free(&good);
    bytes_free(&bad);
    bytes_free(&module);
    fes_destroy(console);
}

/* The same for the DMC sample RAM: the copy that FES keeps wins, and MOJO-8 plays that. */
static void test_dmc_contradictions(void) {
    bytes_t module = builder_cart(0);
    fes_console_t* console = load(&module, false);
    fes_console_t* reference = load(&module, false);
    console_step(console, 24U); /* A sample is playing. */
    bytes_t good = save_state(console);
    bytes_t bad = {NULL, 0U, 0U};
    bytes_add(&bad, good.data, good.size);
    /* Both sections end with the sample RAM. */
    const size_t fes_ram = 96U + section_size(&good, 0U) - FES_DMC_MEMORY_BYTES;
    const size_t mojo_ram = fes_ram + section_size(&good, 1U);
    CHECK(memcmp(good.data + fes_ram, good.data + mojo_ram, FES_DMC_MEMORY_BYTES) == 0);

    /* Other samples in the MOJO-8 half are neither heard nor saved again. */
    for (size_t i = 0U; i < FES_DMC_MEMORY_BYTES; ++i) {
        bad.data[mojo_ram + i] ^= 0xFFU;
    }
    put_mojo_crc(&bad);
    CHECK_INT(fes_state_load(console, bad.data, bad.size), FES_OK);
    bytes_t again = save_state(console);
    CHECK(same_bytes(&again, &good));
    bytes_free(&again);
    CHECK_INT(fes_state_load(reference, good.data, good.size), FES_OK);
    for (int i = 0; i < 20; ++i) {
        CHECK(step(console) == step(reference));
    }

    /* Other samples in the FES half reach MOJO-8. */
    memcpy(bad.data, good.data, good.size);
    for (size_t i = 0U; i < FES_DMC_MEMORY_BYTES; ++i) {
        bad.data[fes_ram + i] ^= 0xFFU;
    }
    put_crc(&bad);
    CHECK_INT(fes_state_load(console, bad.data, bad.size), FES_OK);
    uint8_t memory[FES_DMC_MEMORY_BYTES];
    CHECK(fes_debug_get_dmc_memory(console, memory));
    CHECK(memcmp(memory, bad.data + fes_ram, sizeof(memory)) == 0);
    again = save_state(console);
    CHECK(memcmp(again.data + fes_ram, memory, sizeof(memory)) == 0);
    CHECK(memcmp(again.data + mojo_ram, memory, sizeof(memory)) == 0);
    CHECK_INT(fes_state_load(reference, good.data, good.size), FES_OK);
    int differences = 0;
    for (int i = 0; i < 20; ++i) {
        differences += step(console) != step(reference) ? 1 : 0;
    }
    CHECK(differences > 0);
    /* Now both halves agree, so the result survives another round trip. */
    CHECK_INT(fes_state_load(console, again.data, again.size), FES_OK);
    bytes_t twice = save_state(console);
    CHECK(same_bytes(&twice, &again));
    bytes_free(&twice);
    bytes_free(&again);
    bytes_free(&good);
    bytes_free(&bad);
    bytes_free(&module);
    fes_destroy(console);
    fes_destroy(reference);
}

/* A layout that lacks next_sweep in each of 45 streams, as during the development of version 1. All
 * player records are zero at power-on, so removing 45 zero bytes reproduces it. */
static void test_old_audio_layout(void) {
    wb_t b;
    wb_init(&b);
    wb_empty(&b, "fes_init");
    wb_empty(&b, "fes_update");
    fes_console_t* console = console_new(false);
    console_load(console, &b);
    bytes_t old = save_state(console);
    const size_t core_size = section_size(&old, 0U);
    const size_t end = 96U + core_size;
    const size_t removed = 9U * 5U;
    REQUIRE(end >= removed && end <= old.size);
    memmove(old.data + end - removed, old.data + end, old.size - end);
    old.size -= removed;
    fes_writer_t header = {old.data, 16U};
    fes_put_u64(&header, old.size);
    header.pos = 64U;
    fes_put_u64(&header, core_size - removed);
    put_crc(&old);
    console_step(console, 1U);
    bytes_t before = save_state(console);
    expect_refused(console, old.data, old.size, FES_ERR_BAD_FORMAT, &before);
    bytes_free(&before);
    bytes_free(&old);
    fes_destroy(console);
}

/* MOJO-8 refuses its section last, when the larger CHR pool has already been allocated. */
static void test_refused_growth(void) {
    static const uint8_t bad_pixels[64] = {4U};
    wb_t b;
    wb_init(&b);
    wb_data(&b, 0U, bad_pixels, sizeof(bad_pixels));
    (void)wb_func(&b, "fes_init", "()");
    (void)API(&b, "fes_apu_pulse", 0, 253, 2, 0x1F, 0, 0);
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    wb_if_frame(&b, 0);
    /* Invalid pixels do not create banks either. */
    const uint32_t bank = API(&b, "fes_chr_load_bank_indexed", 400, 0, 64);
    const uint32_t tile = API(&b, "fes_chr_set_tile", 400, 0, 0, 64);
    wb_end(&b);
    wb_if_frame(&b, 1);
    (void)API(&b, "fes_chr_map_1k", 0, 300);
    (void)API(&b, "fes_pal_set_backdrop", 23);
    wb_const(&b, 1);
    wb_op(&b, 0x40U); /* memory.grow: a second allocation to discard on refusal */
    wb_op(&b, 0U);
    wb_op(&b, WB_DROP);
    wb_end(&b);
    wb_end(&b);
    fes_console_t* console = console_new(true);
    console_load(console, &b);
    const size_t size = fes_state_size(console);
    console_step(console, 1U);
    CHECK_INT(result(console, bank), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(result(console, tile), FES_ERR_OUT_OF_RANGE);
    CHECK_INT(fes_state_size(console), size);
    bytes_t small = save_state(console);
    console_step(console, 1U);
    bytes_t large = save_state(console);
    CHECK_INT(large.size - size, 45 * 1024);
    static uint8_t pixels[FES_SCREEN_WIDTH * FES_SCREEN_HEIGHT];
    static int16_t pcm[2U * FES_AUDIO_FRAMES_PER_STEP];
    CHECK(pcm_swing(console) > 0);
    memcpy(pixels, fes_get_framebuffer_indices(console), sizeof(pixels));
    memcpy(pcm, fes_get_audio_pcm(console, NULL), sizeof(pcm));
    CHECK_INT(fes_state_load(console, small.data, small.size), FES_OK);

    const size_t mojo = 96U + section_size(&large, 0U);
    large.data[mojo + section_size(&large, 1U) - 1U] ^= 1U;
    put_crc(&large);
    expect_refused(console, large.data, large.size, FES_ERR_BAD_FORMAT, &small);
    static fes_debug_video_t video;
    CHECK(fes_debug_get_video(console, &video));
    CHECK_INT(video.chr_bank_count, FES_CHR_BANK_COUNT);
    CHECK_INT(fes_state_size(console), small.size);
    console_step(console, 1U);
    CHECK(memcmp(pixels, fes_get_framebuffer_indices(console), sizeof(pixels)) == 0);
    CHECK(memcmp(pcm, fes_get_audio_pcm(console, NULL), sizeof(pcm)) == 0);
    bytes_free(&small);
    bytes_free(&large);
    fes_destroy(console);
}

/* The sound driver's position must be one that playing the bank could have reached. */
static void test_audio_values(void) {
    bytes_t module = builder_cart(0);
    fes_console_t* console = load(&module, false);
    console_step(console, 3U);
    bytes_t state = save_state(console);
    /* Song 0 plays on pulse 1 and the triangle; its record is the last one of the core section. */
    enum { STREAM = 27, PLAYER = 9 + 5 * STREAM, TAIL = 1 + 4 + 4096 };
    const size_t bgm = 96U + section_size(&state, 0U) - TAIL - PLAYER;
    const size_t pulse = bgm + 9U;
    static const struct {
        size_t offset;
        uint8_t before;
        uint8_t after;
        fes_status_t status;
    } changes[] = {
        {3U, 0U, 1U, FES_ERR_BAD_FORMAT},              /* Song number. */
        {9U + 5U, 7U, 0U, FES_ERR_BAD_FORMAT},         /* Note length. */
        {9U + 14U, 1U, 8U, FES_ERR_BAD_FORMAT},        /* Period above 2047. */
        {9U + 19U, 27U, 26U, FES_OK},                  /* Position: the first note, */
        {9U + 19U, 27U, 25U, FES_ERR_BAD_FORMAT},      /* the argument of LENGTH, */
        {9U + 19U, 27U, 29U, FES_ERR_BAD_FORMAT},      /* past the end. */
        {9U + STREAM, 0U, 1U, FES_ERR_BAD_FORMAT},     /* A channel the song does not use. */
    };
    CHECK_INT(state.data[pulse], 1);
    for (size_t i = 0U; i < sizeof(changes) / sizeof(changes[0]); ++i) {
        uint8_t* byte = &state.data[bgm + changes[i].offset];
        CHECK_INT(*byte, changes[i].before);
        *byte = changes[i].after;
        put_crc(&state);
        if (fes_state_load(console, state.data, state.size) != changes[i].status) {
            fprintf(stderr, "change %zu\n", i);
            CHECK(false);
        }
        *byte = changes[i].before;
    }
    bytes_free(&state);
    bytes_free(&module);
    fes_destroy(console);
}

/* Globals of every type, tables that grow, and segments that are dropped. */
static void test_vm_values(void) {
    static const uint8_t tables[] = {
        2U, 0x70U, 1U, 2U, 5U, /* funcref, 2..5 elements */
        0x6FU, 0U, 1U,         /* externref, 1 element */
    };
    static const uint8_t globals[] = {
        6U,
        0x7EU, 1U, 0x42U, 0x7BU, WB_END,   /* mutable i64 -5 */
        0x7EU, 0U, 0x42U, 7U, WB_END,      /* constant i64 7 */
        0x7FU, 0U, 0x41U, 9U, WB_END,      /* constant i32 9 */
        0x70U, 1U, 0xD0U, 0x70U, WB_END,   /* mutable funcref, null */
        0x6FU, 1U, 0xD0U, 0x6FU, WB_END,   /* mutable externref, null */
        0x7CU, 1U, 0x44U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U, WB_END, /* mutable f64 */
    };
    static const uint8_t elements[] = {
        4U,
        1U, 0U, 1U, 1U,                                       /* passive: function 1 */
        4U, 0x41U, 0U, WB_END, 1U, 0xD0U, 0x70U, WB_END,       /* active: ref.null func */
        6U, 1U, 0x41U, 0U, WB_END, 0x6FU, 1U, 0xD0U, 0x6FU, WB_END, /* active: ref.null extern */
        3U, 0U, 1U, 1U,                                       /* declarative: function 1 */
    };
    static const uint8_t data_count[] = {2U};
    static const uint8_t data[] = {2U, 0U, 0x41U, 0U, WB_END, 1U, 'a', 1U, 2U, 'b', 'c'};
    static const uint8_t frame0[] = {
        0xD2U, 1U, 0x24U, 3U,             /* global 3 = function 1 */
        0x41U, 0U, 0x23U, 3U, 0x26U, 0U, /* table.set 0[0] = global 3 */
        0xD2U, 1U, 0x41U, 2U, 0xFCU, 15U, 0U, WB_DROP, /* table.grow 0 by 2 */
        0x23U, 0U, 0x42U, 1U, 0x7DU, 0x24U, 0U,        /* global 0 -= 1 */
    };
    static const uint8_t frame1[] = {
        0x41U, 1U, 0x41U, 0U, 0x41U, 1U, 0xFCU, 12U, 0U, 0U, /* table.init 0 from segment 0 */
        0xFCU, 13U, 0U,                                      /* elem.drop 0 */
        0x41U, 32U, 0x41U, 0U, 0x41U, 2U, 0xFCU, 8U, 1U, 0U, /* memory.init from segment 1 */
        0xFCU, 9U, 1U,                                       /* data.drop 1 */
    };
    wb_t b;
    wb_init(&b);
    wb_import(&b, "fes", "fes_frame_count", "()I");
    (void)wb_func(&b, "fes_init", "()"); /* Function and type 1. */
    wb_increment(&b, 8U);
    wb_end(&b);
    (void)wb_func(&b, "fes_update", "()");
    bytes_t* code = &b.funcs[b.func_count - 1U].code;
    wb_if_frame(&b, 0);
    bytes_add(code, frame0, sizeof(frame0));
    wb_end(&b);
    wb_if_frame(&b, 1);
    bytes_add(code, frame1, sizeof(frame1));
    wb_end(&b);
    wb_if_frame(&b, 2);
    for (int32_t i = 0; i < 4; ++i) { /* table.set, table.init, and both grown slots */
        wb_const(&b, i);
        wb_op(&b, 0x11U); /* call_indirect */
        wb_op(&b, 1U);
        wb_op(&b, 0U);
    }
    wb_end(&b);
    wb_end(&b);
    bytes_add(&b.raw[4], tables, sizeof(tables));
    bytes_add(&b.raw[6], globals, sizeof(globals));
    bytes_add(&b.raw[9], elements, sizeof(elements));
    bytes_add(&b.raw[11], data, sizeof(data));
    bytes_add(&b.raw[12], data_count, sizeof(data_count));
    fes_console_t* console = console_new(false);
    console_load(console, &b);

    bytes_t states[3];
    for (size_t i = 0U; i < 3U; ++i) {
        states[i] = save_state(console);
        console_step(console, 1U);
    }
    /* Forwards and backwards: grown tables shrink again, and dropped segments come back. */
    static const size_t order[] = {0U, 2U, 1U, 0U};
    for (size_t i = 0U; i < 4U; ++i) {
        CHECK_INT(fes_state_load(console, states[order[i]].data, states[order[i]].size), FES_OK);
        for (size_t k = order[i]; k < 3U; ++k) {
            bytes_t again = save_state(console);
            CHECK(same_bytes(&again, &states[k]));
            bytes_free(&again);
            console_step(console, 1U);
        }
        CHECK_INT(peek(console, 8U), 5);
        CHECK_INT(peek(console, 32U), 'b' + 256 * 'c');
    }
    /* What the VM section holds besides linear memory, after 12 bytes of sizes. */
    bytes_t* state = &states[2];
    const size_t aux = 96U + section_size(state, 0U) + section_size(state, 1U) + 12U;
    static const uint8_t minus_six[8] = {0xFAU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU};
    CHECK(memcmp(state->data + aux, minus_six, sizeof(minus_six)) == 0);
    static const struct {
        size_t offset;
        uint8_t before;
        uint8_t after;
        fes_status_t status;
    } changes[] = {
        {0U, 0xFAU, 0x55U, FES_OK},         /* Mutable i64. */
        {8U, 7U, 8U, FES_ERR_BAD_FORMAT},   /* Constant i64. */
        {16U, 9U, 8U, FES_ERR_BAD_FORMAT},  /* Constant i32. */
        {20U, 1U, 2U, FES_OK},              /* funcref: function 2 exists, */
        {20U, 1U, 3U, FES_ERR_BAD_FORMAT},  /* function 3 does not. */
        {24U, 0xFFU, 5U, FES_ERR_BAD_FORMAT}, /* externref: there are no host objects. */
        {28U, 1U, 0xFFU, FES_OK},           /* Mutable f64. */
        {36U, 4U, 1U, FES_ERR_BAD_FORMAT},  /* Table size below the declared minimum, */
        {36U, 4U, 6U, FES_ERR_BAD_FORMAT},  /* above the maximum. */
        {44U, 1U, 3U, FES_ERR_BAD_FORMAT},  /* Table element. */
        {56U, 0xFFU, 1U, FES_ERR_BAD_FORMAT}, /* Element past the end of the table. */
        {68U, 1U, 0U, FES_ERR_BAD_FORMAT},  /* Active data segment. */
        {69U, 1U, 0U, FES_OK},              /* Passive data segment. */
        {70U, 1U, 0U, FES_OK},              /* Passive element segment, */
        {71U, 1U, 0U, FES_ERR_BAD_FORMAT},  /* active, */
        {73U, 1U, 0U, FES_ERR_BAD_FORMAT},  /* declarative. */
        {73U, 1U, 2U, FES_ERR_BAD_FORMAT},
    };
    for (size_t i = 0U; i < sizeof(changes) / sizeof(changes[0]); ++i) {
        uint8_t* byte = &state->data[aux + changes[i].offset];
        CHECK_INT(*byte, changes[i].before);
        *byte = changes[i].after;
        put_crc(state);
        if (fes_state_load(console, state->data, state->size) != changes[i].status) {
            fprintf(stderr, "change %zu\n", i);
            CHECK(false);
        }
        *byte = changes[i].before;
    }
    for (size_t i = 0U; i < 3U; ++i) {
        bytes_free(&states[i]);
    }
    fes_destroy(console);
}

/* ---- Sizes that do not fit, with limits passed in: real memory cannot get there on 64 bits ---- */

static void expect_add(uint64_t total, uint64_t size, uint64_t max, bool fits) {
    uint64_t sum = total;
    CHECK(fes_size_add(&sum, size, max) == fits);
    CHECK(sum == (fits ? total + size : total));
}

static void test_size_add(void) {
    const uint64_t max32 = UINT32_MAX;
    expect_add(0U, 0U, 0U, true);
    expect_add(0U, 1U, 0U, false);
    expect_add(0U, max32, max32, true);
    expect_add(max32, 0U, max32, true);
    expect_add(max32, 1U, max32, false);
    expect_add(1U, max32, max32, false); /* Wraps to 0 in 32 bits. */
    expect_add(max32 - 10U, 10U, max32, true);
    expect_add(max32 - 10U, 11U, max32, false);
    expect_add(max32, max32, max32, false);
    expect_add(max32, max32, UINT64_MAX, true); /* The sum itself is not cut to 32 bits. */
    expect_add(max32 + 1U, 0U, max32, false); /* Too large before the addition. */
    expect_add(0U, max32 + 1U, max32, false);
    expect_add(UINT64_MAX - 1U, 1U, UINT64_MAX, true);
    expect_add(UINT64_MAX, 0U, UINT64_MAX, true);
    expect_add(UINT64_MAX, 1U, UINT64_MAX, false); /* Wraps to 0 in 64 bits. */
    expect_add(1U, UINT64_MAX, UINT64_MAX, false);
    expect_add(UINT64_MAX, UINT64_MAX, UINT64_MAX, false);
    expect_add(2U, UINT64_MAX, max32, false); /* Wraps to 1, which would be below the limit. */
}

/* The globals and tables of a VM section have a u32 for their size, whatever SIZE_MAX is. */
static void test_table_sizes(void) {
    static const struct {
        uint64_t before;
        uint32_t capacity;
        bool fits;
    } cases[] = {
        {0U, 0U, true},
        {0U, 65536U, true},
        {0U, 0x3FFFFFFEU, true},              /* 2^32 - 4 bytes, */
        {3U, 0x3FFFFFFEU, true},              /* UINT32_MAX, */
        {4U, 0x3FFFFFFEU, false},             /* 2^32: one byte too many. */
        {0U, 0x3FFFFFFFU, false},             /* Wraps to 0 in 32 bits, */
        {0U, 0x40000000U, false},             /* to 4, */
        {0U, UINT32_MAX, false},              /* and to 0 again, with the factor. */
        {UINT32_MAX - 4U, 0U, true},
        {UINT32_MAX - 3U, 0U, false},
        {(uint64_t)UINT32_MAX + 1U, 0U, false},
        {UINT64_MAX, 0U, false},
    };
    for (size_t i = 0U; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        uint64_t size = cases[i].before;
        const bool fits = fes_size_add_table(&size, cases[i].capacity, UINT32_MAX);
        const uint64_t added = 4U + 4U * (uint64_t)cases[i].capacity;
        if (fits != cases[i].fits || size != cases[i].before + (fits ? added : 0U)) {
            fprintf(stderr, "table %zu\n", i);
            CHECK(false);
        }
    }
    uint64_t size = 0U;
    CHECK(fes_size_add_table(&size, UINT32_MAX, UINT64_MAX));
    CHECK(size == UINT64_C(0x400000000));
    /* Tables that fit one by one, but not together. */
    size = 0U;
    CHECK(fes_size_add_table(&size, 0x20000000U, UINT32_MAX));
    CHECK(!fes_size_add_table(&size, 0x20000000U, UINT32_MAX));
    CHECK(size == UINT64_C(0x80000004));
}

static void test_state_totals(void) {
    const uint64_t max32 = UINT32_MAX;
    const uint64_t header = 96U;
    const struct {
        fes_state_sizes_t sizes;
        uint64_t max;
        uint64_t total; /* 0: does not fit. */
    } cases[] = {
        {{0U, 0U, 0U}, header, header},
        {{0U, 0U, 0U}, header - 1U, 0U},
        {{1U, 2U, 3U}, header + 6U, header + 6U},
        {{1U, 2U, 3U}, header + 5U, 0U},
        /* Exactly the limit, then one byte more in each section. */
        {{1000U, 2000U, max32 - header - 3000U}, max32, max32},
        {{1001U, 2000U, max32 - header - 3000U}, max32, 0U},
        {{1000U, 2001U, max32 - header - 3000U}, max32, 0U},
        {{1000U, 2000U, max32 - header - 2999U}, max32, 0U},
        {{1000U, 2000U, max32 - header - 2999U}, UINT64_MAX, max32 + 1U},
        /* Each section alone is too large. */
        {{max32, 0U, 0U}, max32, 0U},
        {{0U, max32, 0U}, max32, 0U},
        {{0U, 0U, max32}, max32, 0U},
        {{0U, 0U, max32 + 1U}, max32, 0U},
        /* Developer mode: 65535 pages fit next to a small core section, but not to 64 MiB of CHR. */
        {{20000U, 40000U, 12U + UINT64_C(65535) * 65536U}, max32, UINT64_C(4294961868)},
        {{UINT64_C(65536) * 1024U, 40000U, 12U + UINT64_C(65535) * 65536U}, max32, 0U},
        /* Sums that wrap around in 64 bits. */
        {{UINT64_MAX - header, 0U, 0U}, UINT64_MAX, UINT64_MAX},
        {{UINT64_MAX - header, 0U, 1U}, UINT64_MAX, 0U},
        {{UINT64_MAX - header + 1U, 0U, 0U}, UINT64_MAX, 0U},
        {{UINT64_MAX, 0U, 0U}, UINT64_MAX, 0U},
        {{0U, UINT64_MAX, 0U}, UINT64_MAX, 0U},
        {{0U, 0U, UINT64_MAX}, UINT64_MAX, 0U},
        {{UINT64_MAX, UINT64_MAX, UINT64_MAX}, UINT64_MAX, 0U},
        {{UINT64_C(1) << 63U, UINT64_C(1) << 63U, 0U}, max32, 0U},
    };
    for (size_t i = 0U; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        uint64_t total = 1U;
        const bool fits = fes_state_total(&cases[i].sizes, cases[i].max, &total);
        if (fits != (cases[i].total != 0U) || total != cases[i].total) {
            fprintf(stderr, "total %zu\n", i);
            CHECK(false);
        }
    }
}

/* Counting goes past 32 bits and stops at UINT64_MAX, which no state can include. */
static void test_writer_position(void) {
    fes_writer_t w = {NULL, 0U};
    fes_put_zeros(&w, UINT32_MAX);
    fes_put_u8(&w, 0U);
    CHECK(w.pos == UINT64_C(0x100000000));
    CHECK(fes_put_span(&w, UINT64_MAX - w.pos) == NULL);
    CHECK(w.pos == UINT64_MAX);
    w.pos = UINT64_MAX - 7U;
    fes_put_u64(&w, 0U);
    CHECK(w.pos == UINT64_MAX);
    fes_put_u32(&w, 0U);
    fes_put_bytes(&w, NULL, 0U);
    CHECK(w.pos == UINT64_MAX);
    const fes_state_sizes_t sizes = {w.pos, 0U, 0U};
    uint64_t total;
    CHECK(!fes_state_total(&sizes, UINT64_MAX, &total));
}

/* Exercise the total and VM auxiliary size limits independently. */
static void test_unrepresentable_state(void) {
    bytes_t module = builder_cart(0);
    fes_console_t* console = load(&module, true);
    console_step(console, 10U);
    bytes_t state = save_state(console);
    bytes_t out = {NULL, 0U, 0U};
    bytes_add(&out, state.data, state.size);

    const size_t vm = 96U + section_size(&state, 0U) + section_size(&state, 1U);
    fes_reader_t reader = {state.data, state.size, vm + 8U, true};
    const uint32_t aux = fes_get_u32(&reader);
    REQUIRE(reader.ok && aux > 0U);

    const struct {
        size_t total;
        uint32_t aux;
    } too_small[] = {
        {state.size - 1U, UINT32_MAX},
        {state.size / 2U, UINT32_MAX},
        {96U, UINT32_MAX},
        {95U, UINT32_MAX},
        {0U, UINT32_MAX},
        {SIZE_MAX, aux - 1U},
    };
    for (size_t i = 0U; i < sizeof(too_small) / sizeof(too_small[0]); ++i) {
        const size_t max_total = too_small[i].total;
        const uint32_t max_aux = too_small[i].aux;
        memset(out.data, 0xA5, out.size);
        size_t written = 12345U;
        CHECK_INT(fes_state_size_within(console, max_total, max_aux), 0);
        CHECK_INT(
            fes_state_save_within(console, out.data, out.size, &written, max_total, max_aux),
            FES_ERR_LIMIT
        );
        CHECK(strstr(fes_get_last_error(console), "too large") != NULL);
        CHECK_INT(written, 12345);
        size_t touched = 0U;
        for (size_t k = 0U; k < out.size; ++k) {
            touched += out.data[k] != 0xA5U ? 1U : 0U;
        }
        CHECK_INT(touched, 0);
        /* The limit counts first: a larger buffer would not help. */
        CHECK_INT(
            fes_state_save_within(console, out.data, 0U, NULL, max_total, max_aux), FES_ERR_LIMIT
        );
    }
    /* Exactly at the limit, and with no effect of the failures. */
    CHECK_INT(fes_state_size_within(console, state.size, UINT32_MAX), state.size);
    CHECK_INT(
        fes_state_save_within(console, out.data, out.size, NULL, state.size, UINT32_MAX), FES_OK
    );
    CHECK(same_bytes(&out, &state));
    memset(out.data, 0xA5, out.size);
    CHECK_INT(fes_state_size_within(console, SIZE_MAX, aux), state.size);
    CHECK_INT(fes_state_save_within(console, out.data, out.size, NULL, SIZE_MAX, aux), FES_OK);
    CHECK(same_bytes(&out, &state));
    bytes_free(&out);
    bytes_free(&state);
    bytes_free(&module);
    fes_destroy(console);
}

int main(int argc, char** argv) {
    if (argc > 1) {
        /* Only the determinism test, with a cartridge file. */
        bytes_t module = read_file(argv[1]);
        check_determinism(&module);
        bytes_free(&module);
        printf("%s\n", argv[1]);
        return test_finish();
    }
    RUN(test_determinism);
    RUN(test_memory_size);
    RUN(test_memory_edges);
    RUN(test_external_inputs);
    RUN(test_refused_states);
    RUN(test_hostile_states);
    RUN(test_crash_recovery);
    RUN(test_dev_mode);
    RUN(test_version_1);
    RUN(test_restored_view);
    RUN(test_contradictions);
    RUN(test_dmc_contradictions);
    RUN(test_old_audio_layout);
    RUN(test_refused_growth);
    RUN(test_vm_values);
    RUN(test_audio_values);
    RUN(test_size_add);
    RUN(test_table_sizes);
    RUN(test_state_totals);
    RUN(test_writer_position);
    RUN(test_unrepresentable_state);
    return test_finish();
}
