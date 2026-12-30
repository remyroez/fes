#include "test_util.h"

#include <stdarg.h>

int test_failures;

int test_finish(void) {
    if (test_failures > 0) {
        fprintf(stderr, "%d check(s) failed\n", test_failures);
        return 1;
    }
    return 0;
}

/* ---- Byte buffer ---- */

void bytes_add(bytes_t* b, const void* data, size_t size) {
    if (size == 0U) {
        return;
    }
    if (b->capacity - b->size < size) {
        b->capacity = 2U * (b->size + size);
        b->data = (uint8_t*)realloc(b->data, b->capacity);
        REQUIRE(b->data != NULL);
    }
    memcpy(b->data + b->size, data, size);
    b->size += size;
}

void bytes_u8(bytes_t* b, uint32_t value) {
    const uint8_t byte = (uint8_t)value;
    bytes_add(b, &byte, 1U);
}

void bytes_u32le(bytes_t* b, uint32_t value) {
    for (uint32_t shift = 0U; shift < 32U; shift += 8U) {
        bytes_u8(b, (value >> shift) & 0xFFU);
    }
}

void bytes_u32be(bytes_t* b, uint32_t value) {
    for (uint32_t shift = 32U; shift > 0U; shift -= 8U) {
        bytes_u8(b, (value >> (shift - 8U)) & 0xFFU);
    }
}

void bytes_leb(bytes_t* b, uint32_t value) {
    while (value >= 0x80U) {
        bytes_u8(b, (value & 0x7FU) | 0x80U);
        value >>= 7U;
    }
    bytes_u8(b, value);
}

void bytes_sleb(bytes_t* b, int32_t value) {
    int64_t rest = value;
    for (;;) {
        const uint32_t low = (uint32_t)(rest & 0x7F);
        rest = (rest - (int64_t)low) / 128;
        if ((rest == 0 && (low & 0x40U) == 0U) || (rest == -1 && (low & 0x40U) != 0U)) {
            bytes_u8(b, low);
            return;
        }
        bytes_u8(b, low | 0x80U);
    }
}

void bytes_free(bytes_t* b) {
    free(b->data);
    memset(b, 0, sizeof(*b));
}

static void bytes_name(bytes_t* b, const char* name) {
    bytes_leb(b, (uint32_t)strlen(name));
    bytes_add(b, name, strlen(name));
}

/* ---- WebAssembly module builder ---- */

const api_entry_t api_table[] = {
    {"fes_frame_count", "()I"},
    {"fes_btn_held", "(i)i"},
    {"fes_btn_pressed", "(i)i"},
    {"fes_btn_released", "(i)i"},
    {"fes_rand_u32", "()i"},
    {"fes_rand_seed", "(i)"},
    {"fes_log", "(ii)"},
    {"fes_pal_set_backdrop", "(i)i"},
    {"fes_pal_set_bg", "(iiii)i"},
    {"fes_pal_set_obj", "(iiii)i"},
    {"fes_video_set_mask", "(i)i"},
    {"fes_video_get_status", "()i"},
    {"fes_chr_load_bank_2bpp", "(iii)i"},
    {"fes_chr_load_bank_indexed", "(iii)i"},
    {"fes_chr_set_tile", "(iiii)i"},
    {"fes_chr_map_1k", "(ii)i"},
    {"fes_chr_map_4k", "(ii)i"},
    {"fes_chr_set_bg_table", "(i)i"},
    {"fes_chr_set_obj_table", "(i)i"},
    {"fes_bg_set_mirroring", "(i)i"},
    {"fes_bg_set_scroll", "(ii)i"},
    {"fes_bg_set_tile", "(iiii)i"},
    {"fes_bg_set_attr", "(iiii)i"},
    {"fes_bg_write_tiles", "(iii)i"},
    {"fes_bg_write_attrs", "(iii)i"},
    {"fes_bg_clear", "(iii)i"},
    {"fes_spr_set_mode", "(i)i"},
    {"fes_spr_set", "(iiiiii)i"},
    {"fes_spr_hide", "(i)i"},
    {"fes_spr_clear_all", "()i"},
    {"fes_raster_clear", "()"},
    {"fes_raster_set_split", "(iiii)i"},
    {"fes_raster_watch_scanline", "(ii)i"},
    {"fes_raster_watch_sprite0", "(i)i"},
    {"fes_sfx_load_bank", "(ii)i"},
    {"fes_sfx_play", "(ii)i"},
    {"fes_sfx_stop", "(i)i"},
    {"fes_bgm_load", "(ii)i"},
    {"fes_bgm_play", "(ii)i"},
    {"fes_bgm_stop", "()i"},
    {"fes_bgm_pause", "(i)i"},
    {"fes_apu_pulse", "(iiiiii)i"},
    {"fes_apu_triangle", "(iii)i"},
    {"fes_apu_noise", "(iiii)i"},
    {"fes_apu_dmc_write", "(iii)i"},
    {"fes_apu_dmc_play", "(iiii)i"},
    {"fes_apu_dmc_stop", "()i"},
    {"fes_apu_dmc_level", "(i)i"},
    {"fes_apu_dmc_active", "()i"},
    {"fes_apu_release", "(i)i"},
    {"fes_apu_note_to_period", "(ii)i"},
    {"fes_save_get_size", "()i"},
    {"fes_save_read", "(iii)i"},
    {"fes_save_write", "(iii)i"},
    {"fes_save_commit", "()i"},
};
const size_t api_count = sizeof(api_table) / sizeof(api_table[0]);

void wb_init(wb_t* b) {
    memset(b, 0, sizeof(*b));
    b->min_pages = 1U;
    b->memory_export = "memory";
    b->start = -1;
}

void wb_free(wb_t* b) {
    for (size_t i = 0U; i < b->func_count; ++i) {
        bytes_free(&b->funcs[i].code);
    }
    bytes_free(&b->data);
    bytes_free(&b->custom);
    for (size_t i = 0U; i < WB_SECTIONS; ++i) {
        bytes_free(&b->raw[i]);
    }
}

int wb_func(wb_t* b, const char* export_name, const char* signature) {
    REQUIRE(b->func_count < WB_MAX_FUNCS);
    wb_func_t* f = &b->funcs[b->func_count++];
    f->export_name = export_name;
    f->signature = signature;
    bytes_u8(&f->code, 0U); /* No locals. */
    return (int)(b->func_count - 1U);
}

static bytes_t* wb_code(wb_t* b) {
    REQUIRE(b->func_count > 0U);
    return &b->funcs[b->func_count - 1U].code;
}

void wb_op(wb_t* b, uint32_t opcode) {
    bytes_u8(wb_code(b), opcode);
}

void wb_end(wb_t* b) {
    wb_op(b, WB_END);
}

void wb_empty(wb_t* b, const char* export_name) {
    (void)wb_func(b, export_name, "()");
    wb_end(b);
}

void wb_const(wb_t* b, int32_t value) {
    wb_op(b, 0x41U);
    bytes_sleb(wb_code(b), value);
}

void wb_import(wb_t* b, const char* module, const char* name, const char* signature) {
    REQUIRE(b->import_count < WB_MAX_IMPORTS);
    const wb_import_t import = {module, name, signature};
    b->imports[b->import_count++] = import;
}

static const char* api_signature(const char* name) {
    for (size_t i = 0U; i < api_count; ++i) {
        if (strcmp(api_table[i].name, name) == 0) {
            return api_table[i].signature;
        }
    }
    fprintf(stderr, "unknown API function %s\n", name);
    exit(1);
}

void wb_call(wb_t* b, const char* name) {
    size_t index = 0U;
    while (index < b->import_count && strcmp(b->imports[index].name, name) != 0) {
        ++index;
    }
    if (index == b->import_count) {
        wb_import(b, "fes", name, api_signature(name));
    }
    wb_op(b, 0x10U);
    bytes_leb(wb_code(b), (uint32_t)index);
}

static void wb_op_index(wb_t* b, uint32_t opcode, uint32_t index) {
    wb_op(b, opcode);
    bytes_leb(wb_code(b), index);
}

void wb_local_get(wb_t* b, uint32_t index) {
    wb_op_index(b, 0x20U, index);
}

void wb_global_get(wb_t* b, uint32_t index) {
    wb_op_index(b, 0x23U, index);
}

void wb_global_set(wb_t* b, uint32_t index) {
    wb_op_index(b, 0x24U, index);
}

void wb_load(wb_t* b) {
    wb_op_index(b, 0x28U, 2U);
    wb_op(b, 0U);
}

void wb_store(wb_t* b) {
    wb_op_index(b, 0x36U, 2U);
    wb_op(b, 0U);
}

void wb_increment(wb_t* b, uint32_t address) {
    wb_const(b, (int32_t)address);
    wb_const(b, (int32_t)address);
    wb_load(b);
    wb_const(b, 1);
    wb_op(b, 0x6AU); /* i32.add */
    wb_store(b);
}

void wb_if_frame(wb_t* b, int32_t frame) {
    wb_call(b, "fes_frame_count");
    wb_op(b, 0xA7U); /* i32.wrap_i64 */
    wb_const(b, frame);
    wb_op(b, 0x46U); /* i32.eq */
    wb_op(b, 0x04U); /* if */
    wb_op(b, 0x40U); /* without a result */
}

uint32_t wb_api(wb_t* b, const char* name, size_t arg_count, ...) {
    const char* signature = api_signature(name);
    REQUIRE(strchr(signature, ')') == signature + 1 + arg_count);
    const char result_type = signature[arg_count + 2U];
    const uint32_t slot = b->result_count++;
    if (result_type != '\0') {
        wb_const(b, (int32_t)(WB_RESULTS + 4U * slot));
    }
    va_list args;
    va_start(args, arg_count);
    for (size_t i = 0U; i < arg_count; ++i) {
        wb_const(b, va_arg(args, int));
    }
    va_end(args);
    wb_call(b, name);
    if (result_type == 'I') {
        wb_op(b, 0xA7U);
    }
    if (result_type != '\0') {
        wb_store(b);
    }
    return slot;
}

void wb_data(wb_t* b, uint32_t address, const void* data, size_t size) {
    ++b->data_count;
    bytes_u8(&b->data, 0U);
    bytes_u8(&b->data, 0x41U);
    bytes_sleb(&b->data, (int32_t)address);
    bytes_u8(&b->data, WB_END);
    bytes_leb(&b->data, (uint32_t)size);
    bytes_add(&b->data, data, size);
}

static void add_section(bytes_t* out, uint32_t id, bytes_t* body) {
    bytes_u8(out, id);
    bytes_leb(out, (uint32_t)body->size);
    bytes_add(out, body->data, body->size);
    bytes_free(body);
}

void wb_custom(wb_t* b, const char* name, const void* data, size_t size) {
    bytes_t body = {NULL, 0U, 0U};
    bytes_name(&body, name);
    bytes_add(&body, data, size);
    add_section(&b->custom, 0U, &body);
}

static void add_type(bytes_t* out, const char* signature) {
    const char* end = strchr(signature, ')');
    REQUIRE(signature[0] == '(' && end != NULL);
    bytes_u8(out, 0x60U);
    bytes_leb(out, (uint32_t)(end - signature - 1));
    for (const char* p = signature + 1; p < end; ++p) {
        bytes_u8(out, *p == 'I' ? 0x7EU : 0x7FU);
    }
    bytes_leb(out, (uint32_t)strlen(end + 1));
    for (const char* p = end + 1; *p != '\0'; ++p) {
        bytes_u8(out, *p == 'I' ? 0x7EU : 0x7FU);
    }
}

static void add_memory_type(bytes_t* out, const wb_t* b) {
    bytes_u8(out, b->max_pages != 0U ? 1U : 0U);
    bytes_leb(out, b->min_pages);
    if (b->max_pages != 0U) {
        bytes_leb(out, b->max_pages);
    }
}

/* Adds the generated `body`, unless the test provides its own. Skips empty sections. */
static void add_wb_section(bytes_t* out, const wb_t* b, uint32_t id, bytes_t* body) {
    if (b->raw[id].size > 0U) {
        body->size = 0U;
        bytes_add(body, b->raw[id].data, b->raw[id].size);
    }
    if (body->size > 0U) {
        add_section(out, id, body);
    }
}

bytes_t wb_build(const wb_t* b) {
    static const uint8_t header[8] = {0U, 'a', 's', 'm', 1U, 0U, 0U, 0U};
    bytes_t out = {NULL, 0U, 0U};
    bytes_t s = {NULL, 0U, 0U};
    bytes_add(&out, header, sizeof(header));

    /* One type per function, in index order: imports first. */
    bytes_leb(&s, (uint32_t)(b->import_count + b->func_count));
    for (size_t i = 0U; i < b->import_count; ++i) {
        add_type(&s, b->imports[i].signature);
    }
    for (size_t i = 0U; i < b->func_count; ++i) {
        add_type(&s, b->funcs[i].signature);
    }
    add_section(&out, 1U, &s);

    bytes_leb(&s, (uint32_t)b->import_count + (b->import_memory ? 1U : 0U));
    for (size_t i = 0U; i < b->import_count; ++i) {
        bytes_name(&s, b->imports[i].module);
        bytes_name(&s, b->imports[i].name);
        bytes_u8(&s, 0U);
        bytes_leb(&s, (uint32_t)i);
    }
    if (b->import_memory) {
        bytes_name(&s, "env");
        bytes_name(&s, "memory");
        bytes_u8(&s, 2U);
        add_memory_type(&s, b);
    }
    add_section(&out, 2U, &s);

    bytes_leb(&s, (uint32_t)b->func_count);
    for (size_t i = 0U; i < b->func_count; ++i) {
        bytes_leb(&s, (uint32_t)(b->import_count + i));
    }
    add_section(&out, 3U, &s);

    if (b->table_elements != 0U) {
        bytes_u8(&s, 1U);
        bytes_u8(&s, 0x70U);
        bytes_u8(&s, 0U);
        bytes_leb(&s, b->table_elements);
    }
    add_wb_section(&out, b, 4U, &s);
    if (!b->import_memory) {
        bytes_u8(&s, 1U);
        add_memory_type(&s, b);
        add_section(&out, 5U, &s);
    }
    if (b->global_count > 0U) {
        bytes_leb(&s, b->global_count);
        for (uint32_t i = 0U; i < b->global_count; ++i) {
            const uint8_t global[5] = {0x7FU, 1U, 0x41U, 0U, WB_END};
            bytes_add(&s, global, sizeof(global));
        }
    }
    add_wb_section(&out, b, 6U, &s);

    uint32_t export_count = b->memory_export != NULL ? 1U : 0U;
    for (size_t i = 0U; i < b->func_count; ++i) {
        export_count += b->funcs[i].export_name != NULL ? 1U : 0U;
    }
    bytes_leb(&s, export_count);
    if (b->memory_export != NULL) {
        bytes_name(&s, b->memory_export);
        bytes_u8(&s, 2U);
        bytes_u8(&s, 0U);
    }
    for (size_t i = 0U; i < b->func_count; ++i) {
        if (b->funcs[i].export_name != NULL) {
            bytes_name(&s, b->funcs[i].export_name);
            bytes_u8(&s, 0U);
            bytes_leb(&s, (uint32_t)(b->import_count + i));
        }
    }
    add_section(&out, 7U, &s);

    if (b->start >= 0) {
        bytes_leb(&s, (uint32_t)b->import_count + (uint32_t)b->start);
        add_section(&out, 8U, &s);
    }

    add_wb_section(&out, b, 9U, &s);
    add_wb_section(&out, b, 12U, &s);

    bytes_leb(&s, (uint32_t)b->func_count);
    for (size_t i = 0U; i < b->func_count; ++i) {
        bytes_leb(&s, (uint32_t)b->funcs[i].code.size);
        bytes_add(&s, b->funcs[i].code.data, b->funcs[i].code.size);
    }
    add_section(&out, 10U, &s);

    if (b->data_count > 0U) {
        bytes_leb(&s, b->data_count);
        bytes_add(&s, b->data.data, b->data.size);
    }
    add_wb_section(&out, b, 11U, &s);
    bytes_add(&out, b->custom.data, b->custom.size);
    return out;
}

/* ---- Consoles ---- */

fes_console_t* console_new(bool dev_mode) {
    fes_config_t config;
    memset(&config, 0, sizeof(config));
    config.dev_mode = dev_mode;
    fes_console_t* console = NULL;
    REQUIRE(fes_create(&config, &console) == FES_OK);
    return console;
}

fes_status_t console_try_load(fes_console_t* console, wb_t* b) {
    bytes_t module = wb_build(b);
    const fes_status_t status = fes_load_cartridge(console, module.data, module.size);
    bytes_free(&module);
    wb_free(b);
    return status;
}

void console_load(fes_console_t* console, wb_t* b) {
    const fes_status_t status = console_try_load(console, b);
    if (status != FES_OK) {
        fprintf(
            stderr, "load failed: %s: %s\n", fes_status_string(status), fes_get_last_error(console)
        );
        exit(1);
    }
}

void console_step(fes_console_t* console, uint32_t frames) {
    for (uint32_t i = 0U; i < frames; ++i) {
        const fes_status_t status = fes_step_frame(console);
        if (status != FES_OK) {
            fprintf(
                stderr, "frame failed: %s: %s\n", fes_status_string(status),
                fes_get_last_error(console)
            );
            exit(1);
        }
    }
}

int32_t peek(const fes_console_t* console, uint32_t address) {
    int32_t value = 0;
    REQUIRE(fes_debug_read_memory(console, address, &value, sizeof(value)));
    return value;
}

int32_t result(const fes_console_t* console, uint32_t slot) {
    return peek(console, WB_RESULTS + 4U * slot);
}

uint64_t hash_bytes(uint64_t hash, const void* data, size_t size) {
    const uint8_t* bytes = (const uint8_t*)data;
    for (size_t i = 0U; i < size; ++i) {
        hash = (hash ^ bytes[i]) * UINT64_C(0x100000001B3);
    }
    return hash;
}

uint64_t hash_output(const fes_console_t* console) {
    size_t frames = 0U;
    const int16_t* pcm = fes_get_audio_pcm(console, &frames);
    const uint64_t hash = hash_bytes(
        HASH_START,
        fes_get_framebuffer_indices(console),
        (size_t)FES_SCREEN_WIDTH * FES_SCREEN_HEIGHT
    );
    return hash_bytes(hash, pcm, frames * FES_AUDIO_OUTPUT_CHANNELS * sizeof(*pcm));
}

int32_t pcm_swing(const fes_console_t* console) {
    size_t frames = 0U;
    const int16_t* pcm = fes_get_audio_pcm(console, &frames);
    int32_t low = pcm[0];
    int32_t high = pcm[0];
    for (size_t i = 0U; i < frames * FES_AUDIO_OUTPUT_CHANNELS; ++i) {
        low = pcm[i] < low ? pcm[i] : low;
        high = pcm[i] > high ? pcm[i] : high;
    }
    return high - low;
}

bytes_t read_file(const char* path) {
    bytes_t out = {NULL, 0U, 0U};
    FILE* file = fopen(path, "rb");
    if (file == NULL) {
        fprintf(stderr, "cannot open %s\n", path);
        exit(1);
    }
    uint8_t chunk[4096];
    size_t size;
    while ((size = fread(chunk, 1U, sizeof(chunk), file)) > 0U) {
        bytes_add(&out, chunk, size);
    }
    REQUIRE(fclose(file) == 0);
    return out;
}

uint32_t test_random(uint32_t* state) {
    *state ^= *state << 13U;
    *state ^= *state >> 17U;
    *state ^= *state << 5U;
    return *state;
}
