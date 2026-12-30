#include "png.h"

#include <fes/console.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t signature[] = {137, 'P', 'N', 'G', 13, 10, 26, 10};

static uint32_t crc32(const uint8_t* bytes, size_t n) {
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < n; ++i) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0U);
        }
    }
    return ~crc;
}

static void put_be(uint8_t* p, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        p[3U - i] = (uint8_t)(value >> (8U * i));
    }
}

static void put_le(uint8_t* p, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        p[i] = (uint8_t)(value >> (8U * i));
    }
}

/* The caller fills the body at p + 8 before finalizing the chunk. */
static uint8_t* finish_chunk(uint8_t* p, const char* type, uint32_t length) {
    put_be(p, length);
    memcpy(p + 4, type, 4);
    put_be(p + 8 + length, crc32(p + 4, length + 4U));
    return p + 12 + length;
}

/* Indexed pixel art, one uncompressed DEFLATE block including row filter bytes. */
enum { WIDTH = 160, HEIGHT = 120, RAW = (WIDTH + 1) * HEIGHT, ZSIZE = RAW + 11 };
_Static_assert(RAW <= 65535, "label must fit in one stored block");

static uint8_t pixel(unsigned x, unsigned y) {
    static const uint8_t glyphs[3][7] = {
        {31, 16, 16, 30, 16, 16, 16},
        {31, 16, 16, 30, 16, 16, 31},
        {31, 16, 16, 31, 1, 1, 31}
    };
    if (x < 6 || x >= WIDTH - 6 || y < 6 || y >= HEIGHT - 6) {
        return 1;
    }
    if (y >= 36 && y < 78 && x >= 29 && x < 131) {
        unsigned col = (x - 29) / 6;
        if (glyphs[col / 6][(y - 36) / 6] & (16U >> (col % 6))) {
            return 2;
        }
    }
    if (y >= 89 && y < 97 && x >= 29 && x < 131) {
        return (uint8_t)(3 + (x - 29) / 34);
    }
    return 0;
}

static buffer_t label(void) {
    static const uint8_t palette[] = {
        18, 20, 45, 53, 63, 103, 255, 249, 225, 247, 75, 84, 255, 183, 55, 65, 204, 216
    };
    const size_t size = sizeof(signature) + 4 * 12 + 13 + sizeof(palette) + ZSIZE;
    uint8_t* png = calloc(size, 1);
    if (!png) {
        return (buffer_t){0};
    }
    memcpy(png, signature, sizeof(signature));
    uint8_t* p = png + sizeof(signature);
    put_be(p + 8, WIDTH);
    put_be(p + 12, HEIGHT);
    p[16] = 8;
    p[17] = 3;
    p = finish_chunk(p, "IHDR", 13);
    memcpy(p + 8, palette, sizeof(palette));
    p = finish_chunk(p, "PLTE", sizeof(palette));

    uint8_t* z = p + 8;
    z[0] = 0x78;
    z[1] = 1;
    z[2] = 1;
    z[3] = (uint8_t)RAW;
    z[4] = (uint8_t)(RAW >> 8);
    z[5] = (uint8_t)~z[3];
    z[6] = (uint8_t)~z[4];
    uint8_t* raw = z + 7;
    for (unsigned y = 0; y < HEIGHT; ++y) {
        for (unsigned x = 0; x < WIDTH; ++x) {
            raw[y * (WIDTH + 1) + 1 + x] = pixel(x, y);
        }
    }
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < RAW; ++i) {
        a = (a + raw[i]) % 65521U;
        b = (b + a) % 65521U;
    }
    put_be(raw + RAW, (b << 16) | a);
    p = finish_chunk(p, "IDAT", ZSIZE);
    finish_chunk(p, "IEND", 0);
    return (buffer_t){png, size};
}

/* Locate boundaries only. libfes validates IHDR, IDAT, CRCs and the feSC header. */
static buffer_t find_chunk(buffer_t png, const char* type) {
    if (png.size < sizeof(signature) || memcmp(png.data, signature, sizeof(signature))) {
        return (buffer_t){0};
    }
    size_t pos = sizeof(signature);
    while (png.size - pos >= 12) {
        uint8_t* p = png.data + pos;
        size_t n = ((size_t)p[0] << 24) | ((size_t)p[1] << 16) | ((size_t)p[2] << 8) | p[3];
        if (n > png.size - pos - 12 || n > INT32_MAX) {
            break;
        }
        if (!memcmp(p + 4, type, 4)) {
            return (buffer_t){p + 8, n};
        }
        pos += n + 12;
    }
    return (buffer_t){0};
}

buffer_t unpack_png(buffer_t png) {
    buffer_t chunk = find_chunk(png, "feSC");
    if (chunk.size < 12) {
        return (buffer_t){0};
    }
    return (buffer_t){chunk.data + 12, chunk.size - 12};
}

static buffer_t insert_cart(buffer_t wasm, buffer_t cover, const char** error) {
    buffer_t end = find_chunk(cover, "IEND");
    if (!end.data || end.size || end.data + 4 != cover.data + cover.size) {
        *error = "expected a PNG cover ending with an empty IEND";
        return (buffer_t){0};
    }
    if (wasm.size > INT32_MAX - 12U || cover.size > SIZE_MAX - 24 - wasm.size) {
        *error = "cartridge or cover too large";
        return (buffer_t){0};
    }
    size_t size = cover.size + 24 + wasm.size;
    uint8_t* png = malloc(size);
    if (!png) {
        *error = "not enough memory for the PNG";
        return (buffer_t){0};
    }
    size_t prefix = cover.size - 12;
    memcpy(png, cover.data, prefix);
    uint8_t* body = png + prefix + 8;
    put_le(body, 1); /* version 1, compression 0, flags 0 */
    put_le(body + 4, (uint32_t)wasm.size);
    put_le(body + 8, crc32(wasm.data, wasm.size));
    memcpy(body + 12, wasm.data, wasm.size);
    uint8_t* tail = finish_chunk(png + prefix, "feSC", (uint32_t)wasm.size + 12U);
    memcpy(tail, cover.data + prefix, 12);

    /* Inserting at a known chunk boundary lets the core reject any pre-existing feSC. */
    fes_cart_info_t info;
    if (fes_cart_inspect(png, size, &info) != FES_OK || info.format != FES_CART_FORMAT_PNG) {
        *error = "invalid PNG cover, CRC error or existing feSC chunk";
        free(png);
        return (buffer_t){0};
    }
    return (buffer_t){png, size};
}

buffer_t pack_png(buffer_t wasm, buffer_t cover, const char** error) {
    *error = NULL;
    if (cover.data) {
        return insert_cart(wasm, cover, error);
    }
    buffer_t generated = label();
    if (!generated.data) {
        *error = "not enough memory for the label";
        return (buffer_t){0};
    }
    buffer_t result = insert_cart(wasm, generated, error);
    free(generated.data);
    return result;
}
