#include "libretro.h"

#include <fes/fes.h>
#include <string.h>

#define CROP_ROWS 8U
#define CROP_KEY "fes_overscan_crop"
#define ASPECT_KEY "fes_aspect_ratio"

static retro_environment_t environment;
static retro_video_refresh_t video;
static retro_audio_sample_t audio;
static retro_audio_sample_batch_t audio_batch;
static retro_input_poll_t input_poll;
static retro_input_state_t input_state;
static retro_log_printf_t logger;

static fes_console_t* console;
static bool connected[FES_PLAYER_COUNT];
static bool crop;
static bool ntsc;
static bool awaiting_save;
static uint8_t boot_save[FES_SAVE_AUTO_BYTES];
static uint32_t pixels[FES_SCREEN_WIDTH * FES_SCREEN_HEIGHT];

static const struct button {
    unsigned id;
    uint8_t mask;
    const char* label;
} buttons[] = {
    {RETRO_DEVICE_ID_JOYPAD_A, FES_BTN_A, "A"},
    {RETRO_DEVICE_ID_JOYPAD_B, FES_BTN_B, "B"},
    {RETRO_DEVICE_ID_JOYPAD_SELECT, FES_BTN_SELECT, "Select"},
    {RETRO_DEVICE_ID_JOYPAD_START, FES_BTN_START, "Start"},
    {RETRO_DEVICE_ID_JOYPAD_UP, FES_BTN_UP, "Up"},
    {RETRO_DEVICE_ID_JOYPAD_DOWN, FES_BTN_DOWN, "Down"},
    {RETRO_DEVICE_ID_JOYPAD_LEFT, FES_BTN_LEFT, "Left"},
    {RETRO_DEVICE_ID_JOYPAD_RIGHT, FES_BTN_RIGHT, "Right"},
};
#define BUTTON_COUNT (sizeof(buttons) / sizeof(buttons[0]))

unsigned retro_api_version(void) { return RETRO_API_VERSION; }
unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }

void retro_get_system_info(struct retro_system_info* info) {
    *info = (struct retro_system_info){
        .library_name = "FES (Fantasy Entertainment System)",
        .library_version = "0.1.0",
        .valid_extensions = "wasm|fes|png",
        .need_fullpath = false,
        .block_extract = false,
    };
}

static struct retro_game_geometry geometry(void) {
    const unsigned height = FES_SCREEN_HEIGHT - (crop ? 2U * CROP_ROWS : 0U);
    return (struct retro_game_geometry){
        .base_width = FES_SCREEN_WIDTH,
        .base_height = height,
        .max_width = FES_SCREEN_WIDTH,
        .max_height = FES_SCREEN_HEIGHT,
        .aspect_ratio = ntsc ? 4.0f / 3.0f : (float)FES_SCREEN_WIDTH / (float)height,
    };
}

void retro_get_system_av_info(struct retro_system_av_info* info) {
    info->geometry = geometry();
    info->timing.fps = FES_FRAME_RATE;
    info->timing.sample_rate = FES_AUDIO_SAMPLE_RATE;
}

void retro_set_environment(retro_environment_t cb) {
    static struct retro_variable options[] = {
        {CROP_KEY, "Crop Overscan; disabled|enabled"},
        {ASPECT_KEY, "Aspect Ratio; 1:1|ntsc"},
        {NULL, NULL},
    };
    environment = cb;
    if (cb) cb(RETRO_ENVIRONMENT_SET_VARIABLES, options);
}

static bool option_is(const char* key, const char* expected) {
    struct retro_variable option = {key, NULL};
    return environment(RETRO_ENVIRONMENT_GET_VARIABLE, &option) && option.value &&
           strcmp(option.value, expected) == 0;
}

static void read_options(void) {
    crop = option_is(CROP_KEY, "enabled");
    ntsc = option_is(ASPECT_KEY, "ntsc");
}

void retro_set_video_refresh(retro_video_refresh_t cb) { video = cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { audio = cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch = cb; }
void retro_set_input_poll(retro_input_poll_t cb) { input_poll = cb; }
void retro_set_input_state(retro_input_state_t cb) { input_state = cb; }

void retro_set_controller_port_device(unsigned port, unsigned device) {
    if (port < FES_PLAYER_COUNT) {
        connected[port] = (device & RETRO_DEVICE_MASK) == RETRO_DEVICE_JOYPAD;
    }
}

static void describe_input(void) {
    static struct retro_input_descriptor descriptors[FES_PLAYER_COUNT * BUTTON_COUNT + 1U];
    size_t n = 0;
    for (unsigned port = 0; port < FES_PLAYER_COUNT; ++port) {
        for (size_t i = 0; i < BUTTON_COUNT; ++i) {
            descriptors[n++] = (struct retro_input_descriptor){
                port, RETRO_DEVICE_JOYPAD, 0, buttons[i].id, buttons[i].label
            };
        }
    }
    environment(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, descriptors);
}

static void poll_controllers(void) {
    if (input_poll) input_poll();
    for (unsigned port = 0; port < FES_PLAYER_COUNT; ++port) {
        uint8_t mask = 0;
        if (connected[port] && input_state) {
            for (size_t i = 0; i < BUTTON_COUNT; ++i) {
                if (input_state(port, RETRO_DEVICE_JOYPAD, 0, buttons[i].id)) {
                    mask |= buttons[i].mask;
                }
            }
        }
        fes_set_input(console, port, mask);
    }
}

static void on_log(const char* message, size_t len, void* user) {
    (void)len;
    (void)user;
    if (logger) logger(RETRO_LOG_INFO, "%s\n", message);
}

static bool succeeded(fes_status_t status) {
    if (status != FES_OK && logger) {
        logger(RETRO_LOG_ERROR, "FES: %s (%s)\n", fes_status_string(status),
               fes_get_last_error(console));
    }
    return status == FES_OK;
}

void retro_init(void) {
    struct retro_log_callback log = {0};
    if (environment && environment(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log)) logger = log.log;
    for (unsigned i = 0; i < FES_PLAYER_COUNT; ++i) connected[i] = true;
    /* A NULL resize callback rejects every request above 64 KiB with FES_ERR_LIMIT. */
    const fes_config_t config = {.callbacks = {.on_log = on_log, .on_save_resize_request = NULL}};
    succeeded(fes_create(&config, &console));
}

void retro_unload_game(void) {
    awaiting_save = false;
    fes_unload_cartridge(console);
}

void retro_deinit(void) {
    fes_destroy(console);
    console = NULL;
    logger = NULL;
    awaiting_save = false;
    crop = ntsc = false;
}

bool retro_load_game(const struct retro_game_info* game) {
    if (!console || !environment || !game || !game->data || !game->size) return false;
    enum retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
    if (!environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format)) return false;
    read_options();
    describe_input();

    /* Validate and boot now, while game->data is valid. Give even cartridges without
       save_bytes a full 64 KiB logical address space, including during fes_init. */
    static const uint8_t empty[FES_SAVE_AUTO_BYTES] = {0};
    const fes_status_t status = fes_load_cartridge_with_save(
        console, game->data, game->size, empty, sizeof(empty)
    );
    if (!succeeded(status)) return false;
    memcpy(boot_save, fes_save_data(console, NULL), sizeof(boot_save));
    awaiting_save = true;
    return true;
}

size_t retro_get_memory_size(unsigned id) {
    return id == RETRO_MEMORY_SAVE_RAM && fes_get_cart_info(console) ? FES_SAVE_AUTO_BYTES : 0;
}

void* retro_get_memory_data(unsigned id) {
    /* libfes guarantees a stable pointer up to FES_SAVE_AUTO_BYTES. Both sides
       write the very same bytes, including commits between two retro_run calls. */
    return retro_get_memory_size(id) ? fes_save_data(console, NULL) : NULL;
}

void retro_reset(void) {
    awaiting_save = false;
    if (fes_get_cart_info(console)) succeeded(fes_reset(console));
}

static bool apply_frontend_save(void) {
    if (!awaiting_save) return true;
    uint8_t* save = fes_save_data(console, NULL);
    if (memcmp(boot_save, save, sizeof(boot_save)) == 0) return true;

    /* RetroArch restores .srm AFTER load_game. Import clears the provisional
       dirty flag. Reinstantiate the VM with that SRAM so even the start section
       and fes_init see it. Leave an unchanged boot alone (init may write SRAM). */
    if (!succeeded(fes_save_import(console, save, sizeof(boot_save)))) return false;
    if (!succeeded(fes_reset(console))) {
        /* A boot trap must stay stopped until explicit reset or state load. */
        if (fes_is_faulted(console)) awaiting_save = false;
        return false;
    }
    memcpy(boot_save, save, sizeof(boot_save));
    return true;
}

size_t retro_serialize_size(void) { return fes_state_size(console); }

bool retro_serialize(void* data, size_t size) {
    return data && size >= retro_serialize_size() && fes_get_cart_info(console) &&
           apply_frontend_save() && succeeded(fes_state_save(console, data, size, NULL));
}

bool retro_unserialize(const void* data, size_t size) {
    if (!data || !fes_get_cart_info(console) || !succeeded(fes_state_load(console, data, size))) {
        return false;
    }
    /* Auto-load before the first frame supersedes boot, but never rewinds SRAM. */
    awaiting_save = false;
    return true;
}

void retro_run(void) {
    if (!fes_get_cart_info(console)) return;
    bool changed = false;
    if (environment(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &changed) && changed) {
        read_options();
        struct retro_game_geometry updated = geometry();
        environment(RETRO_ENVIRONMENT_SET_GEOMETRY, &updated);
    }

    poll_controllers();
    if (apply_frontend_save()) {
        awaiting_save = false;
        if (!fes_is_faulted(console)) succeeded(fes_step_frame(console));
    }

    if (video) {
        const unsigned height = geometry().base_height;
        const uint8_t* indices = fes_get_framebuffer_indices(console);
        if (crop) indices += CROP_ROWS * FES_SCREEN_WIDTH;
        for (size_t i = 0; i < height * FES_SCREEN_WIDTH; ++i) {
            pixels[i] = fes_palette_rgb888[indices[i]];
        }
        video(pixels, FES_SCREEN_WIDTH, height, FES_SCREEN_WIDTH * sizeof(*pixels));
    }

    size_t frames;
    const int16_t* pcm = fes_get_audio_pcm(console, &frames);
    if (audio_batch) {
        audio_batch(pcm, frames);
    } else if (audio) {
        for (size_t i = 0; i < frames; ++i) audio(pcm[2U * i], pcm[2U * i + 1U]);
    }
}

bool retro_load_game_special(unsigned type, const struct retro_game_info* games, size_t count) {
    (void)type;
    (void)games;
    (void)count;
    return false;
}

void retro_cheat_reset(void) {}

void retro_cheat_set(unsigned index, bool enabled, const char* code) {
    (void)index;
    (void)enabled;
    (void)code;
}
