#include "internal.h"

#include <stdarg.h>
#include <stdio.h>

fes_status_t fes_error_set(fes_error_t* error, fes_status_t status, const char* format, ...) {
    if (error != NULL) {
        va_list args;
        va_start(args, format);
        (void)vsnprintf(error->text, sizeof(error->text), format, args);
        va_end(args);
    }
    return status;
}

/* ---- fes.meta: a minimal JSON scanner ---- */

typedef struct fes_json {
    const uint8_t* p;
    const uint8_t* end;
} fes_json_t;

#define FES_JSON_MAX_DEPTH 16U

static void fes_json_space(fes_json_t* j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) {
        ++j->p;
    }
}

/* Skips white space, then consumes `c` if it comes next. */
static bool fes_json_accept(fes_json_t* j, uint8_t c) {
    fes_json_space(j);
    if (j->p < j->end && *j->p == c) {
        ++j->p;
        return true;
    }
    return false;
}

static bool fes_json_hex4(fes_json_t* j, uint32_t* out) {
    if (j->end - j->p < 4) {
        return false;
    }
    uint32_t value = 0U;
    for (int i = 0; i < 4; ++i) {
        const uint8_t c = *j->p++;
        uint32_t digit;
        if (c >= '0' && c <= '9') {
            digit = (uint32_t)c - '0';
        } else if (c >= 'a' && c <= 'f') {
            digit = (uint32_t)c - 'a' + 10U;
        } else if (c >= 'A' && c <= 'F') {
            digit = (uint32_t)c - 'A' + 10U;
        } else {
            return false;
        }
        value = (value << 4U) | digit;
    }
    *out = value;
    return true;
}

/* Decodes the part after "\u" (a surrogate pair takes two escapes) into UTF-8. */
static bool fes_json_unicode(fes_json_t* j, uint8_t out[4], size_t* out_size) {
    uint32_t c;
    if (!fes_json_hex4(j, &c) || (c >= 0xDC00U && c <= 0xDFFFU)) {
        return false;
    }
    if (c >= 0xD800U && c <= 0xDBFFU) {
        uint32_t low;
        if (j->end - j->p < 2 || j->p[0] != '\\' || j->p[1] != 'u') {
            return false;
        }
        j->p += 2;
        if (!fes_json_hex4(j, &low) || low < 0xDC00U || low > 0xDFFFU) {
            return false;
        }
        c = 0x10000U + ((c - 0xD800U) << 10U) + (low - 0xDC00U);
    }
    if (c < 0x80U) {
        out[0] = (uint8_t)c;
        *out_size = 1U;
    } else if (c < 0x800U) {
        out[0] = (uint8_t)(0xC0U | (c >> 6U));
        out[1] = (uint8_t)(0x80U | (c & 0x3FU));
        *out_size = 2U;
    } else if (c < 0x10000U) {
        out[0] = (uint8_t)(0xE0U | (c >> 12U));
        out[1] = (uint8_t)(0x80U | ((c >> 6U) & 0x3FU));
        out[2] = (uint8_t)(0x80U | (c & 0x3FU));
        *out_size = 3U;
    } else {
        out[0] = (uint8_t)(0xF0U | (c >> 18U));
        out[1] = (uint8_t)(0x80U | ((c >> 12U) & 0x3FU));
        out[2] = (uint8_t)(0x80U | ((c >> 6U) & 0x3FU));
        out[3] = (uint8_t)(0x80U | (c & 0x3FU));
        *out_size = 4U;
    }
    return true;
}

/*
 * Reads a string into `out`, cutting it if it does not fit. `out_full_size` receives the uncut
 * length. The result can contain invalid UTF-8 from the file; callers pass it to fes_utf8_copy().
 */
static bool fes_json_string(
    fes_json_t* j,
    uint8_t* out,
    size_t out_capacity,
    size_t* out_full_size
) {
    if (!fes_json_accept(j, '"')) {
        return false;
    }
    size_t size = 0U;
    while (j->p < j->end) {
        uint8_t c = *j->p++;
        if (c == '"') {
            *out_full_size = size;
            return true;
        }
        if (c < 0x20U) {
            return false;
        }
        uint8_t bytes[4] = {c, 0U, 0U, 0U};
        size_t byte_count = 1U;
        if (c == '\\') {
            if (j->p == j->end) {
                return false;
            }
            c = *j->p++;
            static const char escapes[] = "\"\\/bfnrt";
            static const char values[] = "\"\\/\b\f\n\r\t";
            const char* escape = c == 0U ? NULL : strchr(escapes, c);
            if (c == 'u') {
                if (!fes_json_unicode(j, bytes, &byte_count)) {
                    return false;
                }
            } else if (escape != NULL) {
                bytes[0] = (uint8_t)values[escape - escapes];
            } else {
                return false;
            }
        }
        for (size_t i = 0U; i < byte_count; ++i, ++size) {
            if (size < out_capacity) {
                out[size] = bytes[i];
            }
        }
    }
    return false;
}

/* Consumes `c` if it comes next, without skipping white space. */
static bool fes_json_take(fes_json_t* j, uint8_t c) {
    if (j->p < j->end && *j->p == c) {
        ++j->p;
        return true;
    }
    return false;
}

/* Skips decimal digits, of which there must be at least one. */
static bool fes_json_digits(fes_json_t* j) {
    const uint8_t* start = j->p;
    while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
        ++j->p;
    }
    return j->p > start;
}

/*
 * The integer part of a number: no leading zeros. What follows a number or literal need not be
 * checked: callers only accept a delimiter there.
 */
static bool fes_json_integer(fes_json_t* j) {
    return fes_json_take(j, '0') || fes_json_digits(j);
}

static bool fes_json_skip_number(fes_json_t* j) {
    (void)fes_json_take(j, '-');
    if (!fes_json_integer(j) || (fes_json_take(j, '.') && !fes_json_digits(j))) {
        return false;
    }
    if (fes_json_take(j, 'e') || fes_json_take(j, 'E')) {
        if (!fes_json_take(j, '+')) {
            (void)fes_json_take(j, '-');
        }
        return fes_json_digits(j);
    }
    return true;
}

/* Skips a number, true, false, or null. */
static bool fes_json_skip_atom(fes_json_t* j) {
    static const char* const literals[] = {"true", "false", "null"};
    for (size_t i = 0U; i < sizeof(literals) / sizeof(literals[0]); ++i) {
        const size_t size = strlen(literals[i]);
        if ((size_t)(j->end - j->p) >= size && memcmp(j->p, literals[i], size) == 0) {
            j->p += size;
            return true;
        }
    }
    return fes_json_skip_number(j);
}

static bool fes_json_skip_value(fes_json_t* j, uint32_t depth) {
    if (depth >= FES_JSON_MAX_DEPTH) {
        return false;
    }
    size_t unused;
    fes_json_space(j);
    if (j->p == j->end) {
        return false;
    }
    if (*j->p == '"') {
        return fes_json_string(j, NULL, 0U, &unused);
    }
    if (*j->p != '{' && *j->p != '[') {
        return fes_json_skip_atom(j);
    }
    const bool object = *j->p++ == '{';
    const uint8_t close = object ? '}' : ']';
    if (fes_json_accept(j, close)) {
        return true;
    }
    do {
        if (object && (!fes_json_string(j, NULL, 0U, &unused) || !fes_json_accept(j, ':'))) {
            return false;
        }
        if (!fes_json_skip_value(j, depth + 1U)) {
            return false;
        }
    } while (fes_json_accept(j, ','));
    return fes_json_accept(j, close);
}

/* Reads a non-negative integer that fits 32 bits. */
static bool fes_json_u32(fes_json_t* j, uint32_t* out) {
    fes_json_space(j);
    const uint8_t* digit = j->p;
    if (!fes_json_integer(j)) {
        return false;
    }
    uint64_t value = 0U;
    for (; digit < j->p; ++digit) {
        value = value * 10U + (uint64_t)(*digit - '0');
        if (value > UINT32_MAX) {
            return false;
        }
    }
    *out = (uint32_t)value;
    return true;
}

/*
 * IDs name save files on the host. The character set rules out path separators, and the first
 * character rules out "..", hidden files, and names that look like options.
 */
static bool fes_cart_id_is_valid(const uint8_t* id, size_t size) {
    if (size == 0U || size > FES_CART_ID_MAX) {
        return false;
    }
    for (size_t i = 0U; i < size; ++i) {
        const uint8_t c = id[i];
        const bool alnum =
            (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (!alnum && (i == 0U || (c != '-' && c != '_' && c != '.'))) {
            return false;
        }
    }
    return true;
}

static bool fes_json_text(fes_json_t* j, char* out, size_t out_size) {
    uint8_t text[256];
    size_t size;
    if (!fes_json_string(j, text, sizeof(text), &size)) {
        return false;
    }
    (void)fes_utf8_copy(out, out_size, text, size < sizeof(text) ? size : sizeof(text));
    return true;
}

static bool fes_meta_field(fes_json_t* j, const char* key, fes_cart_info_t* info) {
    if (strcmp(key, "schema") == 0) {
        uint32_t schema;
        return fes_json_u32(j, &schema) && schema == 1U;
    }
    if (strcmp(key, "id") == 0) {
        uint8_t id[FES_CART_ID_MAX + 1U];
        size_t size;
        if (!fes_json_string(j, id, sizeof(id), &size)) {
            return false;
        }
        if (fes_cart_id_is_valid(id, size)) {
            memcpy(info->id, id, size);
            info->id[size] = '\0';
        }
        return true;
    }
    if (strcmp(key, "title") == 0) {
        return fes_json_text(j, info->title, sizeof(info->title));
    }
    if (strcmp(key, "author") == 0) {
        return fes_json_text(j, info->author, sizeof(info->author));
    }
    if (strcmp(key, "version") == 0) {
        return fes_json_text(j, info->version, sizeof(info->version));
    }
    if (strcmp(key, "save_bytes") == 0) {
        return fes_json_u32(j, &info->save_bytes);
    }
    return fes_json_skip_value(j, 0U);
}

/* Fills the metadata fields of `info`. On malformed input it changes nothing. */
static void fes_meta_parse(const uint8_t* data, size_t size, fes_cart_info_t* info) {
    fes_cart_info_t parsed = *info;
    fes_json_t j = {data, data + size};
    if (!fes_json_accept(&j, '{')) {
        return;
    }
    if (!fes_json_accept(&j, '}')) {
        do {
            uint8_t raw_key[32];
            char key[sizeof(raw_key) + 1U];
            size_t key_size;
            if (!fes_json_string(&j, raw_key, sizeof(raw_key), &key_size) ||
                !fes_json_accept(&j, ':')) {
                return;
            }
            /* A key that does not fit is unknown anyway, as is its shortened form. */
            (void)fes_utf8_copy(
                key, sizeof(key), raw_key, key_size < sizeof(raw_key) ? key_size : sizeof(raw_key)
            );
            if (!fes_meta_field(&j, key, &parsed)) {
                return;
            }
        } while (fes_json_accept(&j, ','));
        if (!fes_json_accept(&j, '}')) {
            return;
        }
    }
    fes_json_space(&j);
    if (j.p != j.end) {
        return;
    }
    parsed.has_meta = true;
    *info = parsed;
}

/* ---- WebAssembly sections ---- */

/*
 * Only what FES needs before handing the module to WAMR, which validates everything else. Reuses
 * fes_reader_t: running past the end of a section makes the image malformed.
 */

enum {
    FES_WASM_SECTION_CUSTOM = 0,
    FES_WASM_SECTION_TABLE = 4,
    FES_WASM_SECTION_MEMORY = 5
};

static uint32_t fes_get_leb_u32(fes_reader_t* r) {
    uint32_t value = 0U;
    for (uint32_t shift = 0U; shift < 35U; shift += 7U) {
        const uint8_t byte = fes_get_u8(r);
        fes_require(r, shift < 28U || byte <= 0x0FU);
        if (!r->ok) {
            return 0U;
        }
        value |= (uint32_t)(byte & 0x7FU) << shift;
        if ((byte & 0x80U) == 0U) {
            return value;
        }
    }
    r->ok = false;
    return 0U;
}

static void fes_get_limits(fes_reader_t* r, uint32_t* out_min, uint32_t* out_max) {
    const uint8_t flags = fes_get_u8(r);
    fes_require(r, flags <= 1U); /* Shared and 64-bit memories are not supported. */
    *out_min = fes_get_leb_u32(r);
    *out_max = (flags & 1U) != 0U ? fes_get_leb_u32(r) : UINT32_MAX;
}

static void fes_wasm_custom_section(fes_reader_t section, fes_cart_image_t* image, bool* has_meta) {
    static const char meta_name[] = "fes.meta";
    const uint32_t name_size = fes_get_leb_u32(&section);
    const uint8_t* name = fes_get_span(&section, name_size);
    if (name == NULL || name_size != sizeof(meta_name) - 1U ||
        memcmp(name, meta_name, name_size) != 0 || *has_meta) {
        return;
    }
    *has_meta = true; /* The first section counts, even if it turns out to be malformed. */
    fes_meta_parse(section.in + section.pos, section.size - section.pos, &image->info);
}

static fes_status_t fes_wasm_scan(fes_cart_image_t* image, fes_error_t* error) {
    static const uint8_t header[8] = {0x00U, 'a', 's', 'm', 1U, 0U, 0U, 0U};
    if (image->wasm_size > UINT32_MAX) {
        return fes_error_set(error, FES_ERR_LIMIT, "WebAssembly module is larger than 4 GiB");
    }
    if (image->wasm_size < sizeof(header) || memcmp(image->wasm, header, sizeof(header)) != 0) {
        return fes_error_set(error, FES_ERR_BAD_FORMAT, "not a WebAssembly 1.0 module");
    }

    bool has_meta = false;
    bool has_memory = false;
    fes_reader_t r = {image->wasm, image->wasm_size, sizeof(header), true};
    while (r.ok && r.pos < r.size) {
        const uint8_t id = fes_get_u8(&r);
        const uint32_t size = fes_get_leb_u32(&r);
        const uint8_t* start = fes_get_span(&r, size);
        if (start == NULL) {
            break;
        }
        fes_reader_t section = {start, size, 0U, true};
        if (id == FES_WASM_SECTION_CUSTOM) {
            fes_wasm_custom_section(section, image, &has_meta);
        } else if (id == FES_WASM_SECTION_MEMORY) {
            const uint32_t count = fes_get_leb_u32(&section);
            fes_require(&section, count == 1U && !has_memory);
            fes_get_limits(&section, &image->info.memory_min_pages, &image->info.memory_max_pages);
            has_memory = true;
        } else if (id == FES_WASM_SECTION_TABLE) {
            const uint32_t count = fes_get_leb_u32(&section);
            for (uint32_t i = 0U; i < count && section.ok; ++i) {
                uint32_t min;
                uint32_t max;
                (void)fes_get_u8(&section); /* Element type. */
                fes_get_limits(&section, &min, &max);
                if (min > image->table_max_elements) {
                    image->table_max_elements = min;
                }
            }
        }
        if (!section.ok) {
            return fes_error_set(
                error, FES_ERR_BAD_FORMAT, "malformed or unsupported WebAssembly section %u", id
            );
        }
    }
    if (!r.ok) {
        return fes_error_set(error, FES_ERR_BAD_FORMAT, "WebAssembly module is truncated");
    }
    if (!has_memory) {
        return fes_error_set(
            error, FES_ERR_BAD_FORMAT, "cartridge does not define a linear memory"
        );
    }
    return FES_OK;
}

/* ---- PNG container ---- */

static const uint8_t fes_png_signature[8] = {0x89U, 'P', 'N', 'G', '\r', '\n', 0x1AU, '\n'};

static uint32_t fes_load_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24U) | ((uint32_t)p[1] << 16U) | ((uint32_t)p[2] << 8U) |
           (uint32_t)p[3];
}

/* Parses the payload of a feSC chunk (docs/spec.md section 5.3). */
static fes_status_t fes_png_cart_chunk(
    const uint8_t* chunk,
    size_t size,
    fes_cart_image_t* image,
    fes_error_t* error
) {
    fes_reader_t r = {chunk, size, 0U, true};
    const uint8_t version = fes_get_u8(&r);
    const uint8_t compression = fes_get_u8(&r);
    const uint16_t flags = fes_get_u16(&r);
    const uint32_t wasm_size = fes_get_u32(&r);
    const uint32_t crc = fes_get_u32(&r);
    if (!r.ok) {
        return fes_error_set(error, FES_ERR_BAD_FORMAT, "feSC chunk is too short");
    }
    if (version != 1U || compression != 0U || flags != 0U) {
        return fes_error_set(
            error,
            FES_ERR_UNSUPPORTED,
            "unsupported feSC chunk (version %u, compression %u, flags %u)",
            version,
            compression,
            flags
        );
    }
    if (wasm_size != size - r.pos) {
        return fes_error_set(error, FES_ERR_BAD_FORMAT, "feSC payload size does not match");
    }
    if (fes_crc32(0U, chunk + r.pos, wasm_size) != crc) {
        return fes_error_set(error, FES_ERR_BAD_FORMAT, "feSC payload CRC does not match");
    }
    image->wasm = chunk + r.pos;
    image->wasm_size = wasm_size;
    return FES_OK;
}

static fes_status_t fes_png_scan(
    const uint8_t* data,
    size_t size,
    fes_cart_image_t* image,
    fes_error_t* error
) {
    size_t pos = sizeof(fes_png_signature);
    bool first = true;
    bool has_pixels = false;
    while (size - pos >= 12U) {
        const uint32_t length = fes_load_be32(data + pos);
        const uint8_t* type = data + pos + 4U;
        if (length > 0x7FFFFFFFU || length > size - pos - 12U) {
            break;
        }
        const uint8_t* body = type + 4U;
        if (fes_crc32(0U, type, 4U + (size_t)length) != fes_load_be32(body + length)) {
            return fes_error_set(
                error, FES_ERR_BAD_FORMAT, "PNG chunk CRC does not match at offset %zu", pos
            );
        }
        if (first != (memcmp(type, "IHDR", 4U) == 0) || (first && length != 13U)) {
            return fes_error_set(error, FES_ERR_BAD_FORMAT, "PNG must start with a single IHDR");
        }
        first = false;
        if (memcmp(type, "feSC", 4U) == 0) {
            if (image->wasm != NULL) {
                return fes_error_set(error, FES_ERR_BAD_FORMAT, "PNG has several feSC chunks");
            }
            const fes_status_t status = fes_png_cart_chunk(body, length, image, error);
            if (status != FES_OK) {
                return status;
            }
        }
        has_pixels = has_pixels || memcmp(type, "IDAT", 4U) == 0;
        if (memcmp(type, "IEND", 4U) == 0) {
            if (length != 0U || !has_pixels) {
                return fes_error_set(
                    error,
                    FES_ERR_BAD_FORMAT,
                    has_pixels ? "PNG has a malformed IEND chunk" : "PNG has no IDAT chunk"
                );
            }
            if (size - pos != 12U) {
                return fes_error_set(error, FES_ERR_BAD_FORMAT, "PNG has data after IEND");
            }
            if (image->wasm == NULL) {
                return fes_error_set(
                    error, FES_ERR_BAD_FORMAT, "PNG does not contain a cartridge (feSC chunk)"
                );
            }
            return FES_OK;
        }
        pos += 12U + (size_t)length;
    }
    return fes_error_set(error, FES_ERR_BAD_FORMAT, "PNG is truncated");
}

/* ---- Images ---- */

fes_status_t fes_cart_parse(
    const uint8_t* data,
    size_t size,
    fes_cart_image_t* out,
    fes_error_t* error
) {
    memset(out, 0, sizeof(*out));
    out->info.memory_max_pages = FES_NO_MEMORY_LIMIT;

    fes_status_t status = FES_OK;
    if (size >= sizeof(fes_png_signature) &&
        memcmp(data, fes_png_signature, sizeof(fes_png_signature)) == 0) {
        out->info.format = FES_CART_FORMAT_PNG;
        status = fes_png_scan(data, size, out, error);
    } else if (size >= 4U && memcmp(data, "\0asm", 4U) == 0) {
        out->info.format = FES_CART_FORMAT_WASM;
        out->wasm = data;
        out->wasm_size = size;
    } else {
        return fes_error_set(error, FES_ERR_BAD_FORMAT, "not a .wasm, .fes, or .fes.png cartridge");
    }
    if (status == FES_OK) {
        status = fes_wasm_scan(out, error);
    }
    if (status != FES_OK) {
        return status;
    }

    fes_cart_info_t* info = &out->info;
    info->wasm_size = out->wasm_size;
    fes_sha256(out->wasm, out->wasm_size, info->sha256);
    if (info->id[0] != '\0') {
        memcpy(info->key, info->id, sizeof(info->key));
    } else {
        static const char digits[] = "0123456789abcdef";
        for (size_t i = 0U; i < 16U; ++i) {
            info->key[2U * i] = digits[info->sha256[i] >> 4U];
            info->key[2U * i + 1U] = digits[info->sha256[i] & 0x0FU];
        }
        info->key[32] = '\0';
    }
    return FES_OK;
}

fes_status_t fes_cart_inspect(const void* data, size_t size, fes_cart_info_t* out_info) {
    if (data == NULL || out_info == NULL) {
        return FES_ERR_INVALID_ARG;
    }
    fes_cart_image_t image;
    const fes_status_t status = fes_cart_parse((const uint8_t*)data, size, &image, NULL);
    if (status == FES_OK) {
        *out_info = image.info;
    }
    return status;
}
