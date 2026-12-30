#include "../libretro.h"
#include "test_util.h"

#include <stdarg.h>

#ifdef _WIN32
#include <windows.h>
typedef HMODULE library_t;
typedef FARPROC symbol_t;
#define lookup GetProcAddress
#else
#include <dlfcn.h>
typedef void* library_t;
typedef void* symbol_t;
#define lookup dlsym
#endif

/* Resolve the whole API from the plugin, independently of the copy of libfes
   linked into this executable. Do not cast dlsym's object pointer in ISO C. */
#define ENTRY_POINTS(X) \
    X(unsigned, api_version, (void)) \
    X(unsigned, get_region, (void)) \
    X(void, get_system_info, (struct retro_system_info*)) \
    X(void, get_system_av_info, (struct retro_system_av_info*)) \
    X(void, set_environment, (retro_environment_t)) \
    X(void, set_video_refresh, (retro_video_refresh_t)) \
    X(void, set_audio_sample, (retro_audio_sample_t)) \
    X(void, set_audio_sample_batch, (retro_audio_sample_batch_t)) \
    X(void, set_input_poll, (retro_input_poll_t)) \
    X(void, set_input_state, (retro_input_state_t)) \
    X(void, set_controller_port_device, (unsigned, unsigned)) \
    X(void, init, (void)) \
    X(void, deinit, (void)) \
    X(bool, load_game, (const struct retro_game_info*)) \
    X(bool, load_game_special, (unsigned, const struct retro_game_info*, size_t)) \
    X(void, unload_game, (void)) \
    X(void, reset, (void)) \
    X(void, run, (void)) \
    X(void*, get_memory_data, (unsigned)) \
    X(size_t, get_memory_size, (unsigned)) \
    X(size_t, serialize_size, (void)) \
    X(bool, serialize, (void*, size_t)) \
    X(bool, unserialize, (const void*, size_t)) \
    X(void, cheat_reset, (void)) \
    X(void, cheat_set, (unsigned, bool, const char*))

#define DECLARE(type, name, args) type (RETRO_CALLCONV *name) args;
static struct {
    ENTRY_POINTS(DECLARE)
} core;
#undef DECLARE

static library_t open_core(const char* path) {
#ifdef _WIN32
    library_t lib = LoadLibraryA(path);
#else
    library_t lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!lib) fprintf(stderr, "%s\n", dlerror());
#endif
    REQUIRE(lib);
#define RESOLVE(type, name, args)                                                    \
    do {                                                                             \
        symbol_t address = lookup(lib, "retro_" #name);                              \
        _Static_assert(sizeof(address) == sizeof(core.name), "function pointer");    \
        REQUIRE(address);                                                            \
        memcpy(&core.name, &address, sizeof(address));                               \
    } while (0);
    ENTRY_POINTS(RESOLVE)
#undef RESOLVE
    CHECK(!lookup(lib, "fes_create"));
    CHECK(!lookup(lib, "wasm_runtime_init"));
    return lib;
}

/* Frontend */
typedef struct frame {
    uint32_t rgb[256 * 240];
    int16_t pcm[735 * 2];
} frame_t;

static frame_t output;
static struct retro_game_geometry geometry;
static bool crop, ntsc, updated, reject_format, options_set, descriptors_set, format_set;
static unsigned geometry_calls, polls, videos, batches, errors, messages;
static size_t samples;
static uint8_t pad[2];

static void RETRO_CALLCONV log_message(enum retro_log_level level, const char* fmt, ...) {
    char message[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    CHECK(!strstr(message, "FAIL"));
    if (level == RETRO_LOG_ERROR) ++errors;
    if (strstr(message, "probe%")) ++messages;
}

static bool RETRO_CALLCONV environment(unsigned command, void* data) {
    switch (command) {
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        ((struct retro_log_callback*)data)->log = log_message;
        return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        CHECK_INT(*(enum retro_pixel_format*)data, RETRO_PIXEL_FORMAT_XRGB8888);
        format_set = true;
        return !reject_format;
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS: {
        const struct retro_input_descriptor* d = data;
        unsigned seen[2] = {0};
        for (; d->description; ++d) {
            REQUIRE(d->port < 2 && d->id < 16);
            CHECK(d->device == RETRO_DEVICE_JOYPAD && !d->index && *d->description);
            seen[d->port] |= 1U << d->id;
        }
        /* RetroPad IDs 0, 2..8: B, Select, Start, directions and A. */
        CHECK(seen[0] == 0x1fd && seen[1] == 0x1fd);
        descriptors_set = true;
        return true;
    }
    case RETRO_ENVIRONMENT_SET_VARIABLES: {
        const struct retro_variable* vars = data;
        CHECK(strcmp(vars[0].key, "fes_overscan_crop") == 0);
        CHECK(strstr(vars[0].value, "; disabled|enabled"));
        CHECK(strcmp(vars[1].key, "fes_aspect_ratio") == 0);
        CHECK(strstr(vars[1].value, "; 1:1|ntsc"));
        CHECK(!vars[2].key);
        options_set = true;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable* v = data;
        if (strcmp(v->key, "fes_overscan_crop") == 0) v->value = crop ? "enabled" : "disabled";
        else if (strcmp(v->key, "fes_aspect_ratio") == 0) v->value = ntsc ? "ntsc" : "1:1";
        else return false;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool*)data = updated;
        updated = false;
        return true;
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
        ++geometry_calls;
        geometry = *(struct retro_game_geometry*)data;
        return true;
    default:
        return false;
    }
}

static void RETRO_CALLCONV refresh(const void* data, unsigned w, unsigned h, size_t pitch) {
    REQUIRE(data && w == 256 && h == (crop ? 224U : 240U) && pitch == 1024);
    REQUIRE(geometry.base_width == w && geometry.base_height == h);
    memcpy(output.rgb, data, h * pitch);
    ++videos;
}

static size_t RETRO_CALLCONV batch(const int16_t* data, size_t frames) {
    REQUIRE(data && frames == 735);
    memcpy(output.pcm, data, sizeof(output.pcm));
    ++batches;
    return frames;
}

static void RETRO_CALLCONV sample(int16_t left, int16_t right) {
    REQUIRE(samples < 735);
    output.pcm[samples * 2] = left;
    output.pcm[samples * 2 + 1] = right;
    ++samples;
}

static void RETRO_CALLCONV poll_input(void) { ++polls; }

static int16_t RETRO_CALLCONV input(unsigned port, unsigned device, unsigned index, unsigned id) {
    static const uint8_t masks[] = {
        FES_BTN_B, 0, FES_BTN_SELECT, FES_BTN_START, FES_BTN_UP,
        FES_BTN_DOWN, FES_BTN_LEFT, FES_BTN_RIGHT, FES_BTN_A
    };
    REQUIRE(polls == 1 && port < 2 && device == RETRO_DEVICE_JOYPAD && !index);
    REQUIRE(id < sizeof(masks) && masks[id]);
    return (pad[port] & masks[id]) != 0;
}

static void run(uint8_t p1, uint8_t p2) {
    pad[0] = p1;
    pad[1] = p2;
    polls = videos = batches = 0;
    samples = 0;
    core.run();
    REQUIRE(polls == 1 && videos == 1);
    REQUIRE((batches == 1 && samples == 0) || (!batches && samples == 735));
}

static void check_av(void) {
    struct retro_system_av_info av;
    core.get_system_av_info(&av);
    CHECK(av.timing.fps == 60 && av.timing.sample_rate == 44100);
    CHECK(av.geometry.max_width == 256 && av.geometry.max_height == 240);
    CHECK(av.geometry.base_width == 256 && av.geometry.base_height == (crop ? 224U : 240U));
    float ratio = ntsc ? 4.0f / 3.0f : 256.0f / (crop ? 224.0f : 240.0f);
    CHECK(av.geometry.aspect_ratio == ratio);
    geometry = av.geometry;
}

static uint8_t* load(bytes_t cart) {
    struct retro_game_info game = {.data = cart.data, .size = cart.size};
    format_set = descriptors_set = false;
    REQUIRE(core.load_game(&game));
    CHECK(format_set && descriptors_set);
    check_av();
    CHECK_INT(core.get_memory_size(RETRO_MEMORY_SAVE_RAM), 65536);
    CHECK(!core.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
    CHECK(!core.get_memory_size(RETRO_MEMORY_SYSTEM_RAM));
    uint8_t* ram = core.get_memory_data(RETRO_MEMORY_SAVE_RAM);
    REQUIRE(ram && core.serialize_size());
    return ram;
}

static void unload(void) {
    core.unload_game();
    CHECK(!core.serialize_size());
    CHECK(!core.get_memory_data(RETRO_MEMORY_SAVE_RAM));
    CHECK(!core.get_memory_size(RETRO_MEMORY_SAVE_RAM));
}

static void check_signal(void) {
    bool varied = false, audible = false;
    for (size_t i = 0; i < 256 * 240; ++i) {
        REQUIRE(output.rgb[i] <= 0xffffff);
        varied |= output.rgb[i] != output.rgb[0];
    }
    for (size_t i = 0; i < 735 * 2; ++i) audible |= output.pcm[i] != 0;
    CHECK(varied && audible);
}

static void test_api(void) {
    struct retro_system_info info;
    CHECK_INT(core.api_version(), RETRO_API_VERSION);
    core.get_system_info(&info);
    CHECK(strcmp(info.library_name, "FES (Fantasy Entertainment System)") == 0);
    CHECK(strcmp(info.library_version, "0.1.0") == 0);
    CHECK(strcmp(info.valid_extensions, "wasm|fes|png") == 0);
    CHECK(!info.need_fullpath && !info.block_extract);
    core.set_environment(environment);
    CHECK(options_set);
    core.set_video_refresh(refresh);
    core.set_audio_sample(sample);
    core.set_audio_sample_batch(batch);
    core.set_input_poll(poll_input);
    core.set_input_state(input);
    core.init();
    CHECK_INT(core.get_region(), RETRO_REGION_NTSC);
    CHECK(!core.load_game(NULL));
    const struct retro_game_info bad = {.data = "invalid", .size = 7};
    CHECK(!core.load_game(&bad));
    CHECK(errors > 0);
    CHECK(!core.load_game_special(0, &bad, 1));
    CHECK(!core.serialize_size());
}

/* The probe reads the last SRAM byte only during fes_init, then reports it,
   the oversized write result, the logical size and both inputs through SRAM. */
static void test_sram(void) {
    wb_t b;
    wb_init(&b);
    wb_data(&b, 16, "probe%", 6);
    wb_func(&b, "fes_init", "()");
    API(&b, "fes_log", 16, 6);
    API(&b, "fes_save_read", 65535, 0, 1);
    wb_increment(&b, 0);
    API(&b, "fes_save_write", 65535, 0, 1);
    wb_end(&b);
    wb_func(&b, "fes_update", "()");
    uint32_t slot = API(&b, "fes_save_write", 65536, 0, 1);
    API0(&b, "fes_save_get_size");
    API(&b, "fes_btn_held", 0);
    API(&b, "fes_btn_held", 1);
    API(&b, "fes_save_write", 0, (int)(WB_RESULTS + slot * 4U), 16);
    API(&b, "fes_save_write", 16, 0, 1);
    wb_end(&b);
    bytes_t cart = wb_build(&b);
    wb_free(&b);

    reject_format = true;
    struct retro_game_info game = {.data = cart.data, .size = cart.size};
    CHECK(!core.load_game(&game));
    reject_format = false;
    uint8_t* ram = load(cart);
    run(0, 0);
    CHECK(messages == 1 && ram[65535] == 1 && ram[16] == 1);
    static const uint8_t expected[] = {0xfc, 0xff, 0xff, 0xff, 0, 0, 1, 0}; /* -4, 65536 */
    CHECK(memcmp(ram, expected, sizeof(expected)) == 0);
    for (unsigned i = 0; i < 8; ++i) {
        run((uint8_t)(1U << i), (uint8_t)(128U >> i));
        CHECK_INT(ram[8], 1U << i);
        CHECK_INT(ram[12], 128U >> i);
    }
    core.set_controller_port_device(1, RETRO_DEVICE_NONE);
    run(0, 255);
    CHECK_INT(ram[12], 0);
    core.set_controller_port_device(1, RETRO_DEVICE_JOYPAD);
    unload();

    ram = load(cart);
    bytes_free(&cart); /* retro_load_game is the last permitted access to game->data. */
    ram[65535] = 41;
    const size_t size = core.serialize_size();
    uint8_t* state = malloc(size);
    REQUIRE(state);
    /* Failure before frame one must not cancel pending SRAM adoption. */
    CHECK(!core.unserialize("bad", 3));
    run(0, 0);
    CHECK(ram[65535] == 42 && ram[16] == 42);
    REQUIRE(core.serialize(state, size));
    core.reset();
    CHECK(ram == core.get_memory_data(RETRO_MEMORY_SAVE_RAM));
    CHECK_INT(ram[65535], 43);
    REQUIRE(core.unserialize(state, size));
    run(0, 0);
    CHECK(ram[65535] == 43 && ram[16] == 42);
    CHECK_INT(core.get_memory_size(RETRO_MEMORY_SAVE_RAM), 65536);
    free(state);
    unload();
}

static void test_boot_trap(void) {
    wb_t b;
    wb_init(&b);
    wb_func(&b, "fes_init", "()");
    API(&b, "fes_save_read", 0, 0, 1);
    wb_const(&b, 0);
    wb_load(&b);
    wb_op(&b, 0x04U); /* if the restored save is nonzero, trap */
    wb_op(&b, 0x40U);
    wb_op(&b, WB_UNREACHABLE);
    wb_op(&b, WB_END);
    wb_end(&b);
    wb_empty(&b, "fes_update");
    bytes_t cart = wb_build(&b);
    wb_free(&b);
    uint8_t* ram = load(cart);
    bytes_free(&cart);
    ram[0] = 1;
    const unsigned before = errors;
    run(0, 0);
    CHECK_INT(errors, before + 1);
    run(0, 0);
    CHECK_INT(errors, before + 1);
    CHECK_INT(ram[0], 1);
    static const int16_t silence[735 * 2] = {0};
    CHECK(memcmp(output.pcm, silence, sizeof(silence)) == 0);
    ram[0] = 0;
    core.reset();
    run(0, 0);
    CHECK_INT(errors, before + 1);
    unload();
}

static void replay(void) {
    const size_t size = core.serialize_size();
    uint8_t* state = malloc(size);
    uint8_t* copy = malloc(size);
    frame_t* frames = malloc(20 * sizeof(*frames));
    REQUIRE(state && copy && frames);
    CHECK(!core.serialize(state, size - 1));
    REQUIRE(core.serialize(state, size));
    for (int i = 0; i < 20; ++i) {
        run(FES_BTN_RIGHT | FES_BTN_B, 0);
        frames[i] = output;
    }
    REQUIRE(core.unserialize(state, size));
    state[size / 2] ^= 1;
    CHECK(!core.unserialize(state, size));
    state[size / 2] ^= 1;
    CHECK(!core.unserialize(state, size - 1));
    REQUIRE(core.serialize(copy, size));
    CHECK(memcmp(copy, state, size) == 0);
    for (int i = 0; i < 20; ++i) {
        run(FES_BTN_RIGHT | FES_BTN_B, 0);
        CHECK(memcmp(frames[i].rgb, output.rgb, sizeof(output.rgb)) == 0);
        CHECK(memcmp(frames[i].pcm, output.pcm, sizeof(output.pcm)) == 0);
    }
    CHECK_INT(core.serialize_size(), size);
    free(frames);
    free(copy);
    free(state);
}

static void test_suite(bytes_t cart) {
    uint8_t* ram = load(cart);
    run(FES_BTN_UP, 0);
    run(FES_BTN_UP | FES_BTN_A, 0); /* Input & SRAM */
    run(0, 0);
    run(FES_BTN_A, 0);
    CHECK(memcmp(ram, "NS", 2) == 0 && ram[4] == 1);
    static uint8_t saved[65536];
    memcpy(saved, ram, sizeof(saved));
    unload();

    ram = load(cart);
    CHECK(!ram[0]);
    memcpy(ram, saved, sizeof(saved));
    run(FES_BTN_UP | FES_BTN_START, 0);
    run(FES_BTN_A, 0);
    CHECK_INT(ram[4], 2);
    core.reset();
    run(FES_BTN_UP, 0);
    run(0, 0);
    run(FES_BTN_UP | FES_BTN_START, 0); /* APU */
    run(FES_BTN_A, 0);
    check_signal();
    CHECK_INT(batches, 1);
    replay();
    unload();
}

static void compare_next(fes_console_t* direct, uint8_t keys) {
    REQUIRE(fes_set_input(direct, 0, keys) == FES_OK);
    REQUIRE(fes_set_input(direct, 1, 0) == FES_OK);
    REQUIRE(fes_step_frame(direct) == FES_OK);
    run(keys, 0);
    static uint32_t rgb[256 * 240];
    REQUIRE(fes_convert_xrgb8888(direct, rgb, 256 * sizeof(*rgb)) == FES_OK);
    const size_t offset = crop ? 8 * 256 : 0;
    CHECK(memcmp(rgb + offset, output.rgb, sizeof(rgb) - 2 * offset * sizeof(*rgb)) == 0);
    CHECK(memcmp(fes_get_audio_pcm(direct, NULL), output.pcm, sizeof(output.pcm)) == 0);
}

static void check_text(fes_console_t* direct, unsigned x, unsigned y, const char* text) {
    fes_debug_video_t v;
    REQUIRE(fes_debug_get_video(direct, &v));
    while (*text) {
        CHECK_INT(v.tiles[0][y * 32 + x], *text - 32);
        ++x;
        ++text;
    }
}

static void change_options(fes_console_t* direct, bool new_crop, bool new_ntsc) {
    const unsigned before = geometry_calls;
    crop = new_crop;
    ntsc = new_ntsc;
    updated = true;
    compare_next(direct, 0);
    CHECK_INT(geometry_calls, before + 1);
    CHECK(geometry.aspect_ratio == (ntsc ? 4.0f / 3.0f : 256.0f / (crop ? 224.0f : 240.0f)));
    check_av();
}

static void exchange_states(fes_console_t* direct) {
    const size_t size = fes_state_size(direct);
    REQUIRE(size == core.serialize_size());
    uint8_t* state = malloc(size);
    REQUIRE(state);

    /* Deliberately desynchronize before each transfer. Auto-load directly
       after retro_load_game, with a different .srm from the initial zeros. */
    console_step(direct, 7);
    REQUIRE(fes_state_save(direct, state, size, NULL) == FES_OK);
    REQUIRE(core.unserialize(state, size));
    for (int i = 0; i < 20; ++i) {
        compare_next(direct, FES_BTN_RIGHT | FES_BTN_B);
    }
    check_signal();
    for (int i = 0; i < 5; ++i) run(FES_BTN_A | FES_BTN_RIGHT, 0);
    REQUIRE(core.serialize(state, size));
    REQUIRE(fes_state_load(direct, state, size) == FES_OK);
    for (int i = 0; i < 20; ++i) {
        compare_next(direct, i < 6 ? FES_BTN_A | FES_BTN_RIGHT : FES_BTN_RIGHT);
    }
    check_signal();
    free(state);
}

static void test_bros(bytes_t cart) {
    fes_console_t* direct = console_new(false);
    REQUIRE(fes_load_cartridge(direct, cart.data, cart.size) == FES_OK);
    uint8_t* ram = load(cart);
    compare_next(direct, 0);
    check_text(direct, 10, 15, "PRESS START");
    compare_next(direct, FES_BTN_START);
    check_text(direct, 16, 1, "1-1");
    check_signal();
    change_options(direct, true, false);
    change_options(direct, true, true);
    core.set_audio_sample_batch(NULL);
    change_options(direct, false, false);
    CHECK_INT(samples, 735);
    core.set_audio_sample_batch(batch);
    replay();
    for (unsigned i = 0; i < 46; ++i) run(FES_BTN_RIGHT | FES_BTN_B, 0);
    REQUIRE(memcmp(ram, "SFB1", 4) == 0 && ram[4] != 0);
    static uint8_t saved[65536];
    memcpy(saved, ram, sizeof(saved));
    unload();

    /* Compare the very first title screen with a console given SRAM BEFORE init. */
    REQUIRE(fes_load_cartridge_with_save(direct, cart.data, cart.size, saved, 256) == FES_OK);
    ram = load(cart);
    memcpy(ram, saved, sizeof(saved));
    compare_next(direct, 0);
    check_text(direct, 12, 18, "000200");
    compare_next(direct, FES_BTN_START);
    unload();

    ram = load(cart);
    memcpy(ram, saved, sizeof(saved));
    exchange_states(direct);
    unload();
    fes_destroy(direct);
}

int main(int argc, char** argv) {
    REQUIRE(argc >= 2 && argc <= 4);
    library_t lib = open_core(argv[1]);
    RUN(test_api);
    RUN(test_sram);
    RUN(test_boot_trap);
    if (argc >= 3) {
        bytes_t suite = read_file(argv[2]);
        test_suite(suite);
        bytes_free(&suite);
        printf("tested %s\n", argv[2]);
    }
    if (argc >= 4) {
        bytes_t bros = read_file(argv[3]);
        test_bros(bros);
        bytes_free(&bros);
        printf("tested %s including 20 frames each way\n", argv[3]);
    }
    core.deinit();
#ifdef _WIN32
    CHECK(FreeLibrary(lib));
#else
    CHECK_INT(dlclose(lib), 0);
#endif
    return test_finish();
}
