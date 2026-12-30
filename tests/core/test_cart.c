/* Cartridge formats: raw modules, PNG containers, metadata, and hashes. */

#include "internal.h"
#include "test_util.h"

static bytes_t minimal_module(const char* meta) {
    wb_t b;
    wb_init(&b);
    wb_empty(&b, "fes_init");
    wb_empty(&b, "fes_update");
    if (meta != NULL) {
        wb_custom(&b, "fes.meta", meta, strlen(meta));
    }
    bytes_t module = wb_build(&b);
    wb_free(&b);
    return module;
}

/* Bit by bit, independently of the table-driven code under test. */
static uint32_t slow_crc32(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFU;
    for (size_t i = 0U; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1U) ^ ((crc & 1U) != 0U ? 0xEDB88320U : 0U);
        }
    }
    return ~crc;
}

static void test_hashes(void) {
    static const struct {
        const char* text;
        const char* sha256;
    } vectors[] = {
        /* FIPS 180-4 examples; the last two cross the padding boundaries. */
        {"", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        {"abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
        {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
         "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
        {"abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqr"
         "lmnopqrsmnopqrstnopqrstu",
         "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1"},
    };
    for (size_t i = 0U; i < sizeof(vectors) / sizeof(vectors[0]); ++i) {
        uint8_t hash[FES_SHA256_BYTES];
        char hex[2U * FES_SHA256_BYTES + 1U];
        fes_sha256(vectors[i].text, strlen(vectors[i].text), hash);
        for (size_t j = 0U; j < sizeof(hash); ++j) {
            (void)snprintf(hex + 2U * j, 3U, "%02x", hash[j]);
        }
        CHECK(strcmp(hex, vectors[i].sha256) == 0);
    }

    CHECK_INT(fes_crc32(0U, "123456789", 9U), 0xCBF43926U);
    uint8_t data[100];
    uint32_t random = 1U;
    for (size_t i = 0U; i < sizeof(data); ++i) {
        data[i] = (uint8_t)test_random(&random);
    }
    for (size_t size = 0U; size <= sizeof(data); ++size) {
        const size_t split = size / 3U;
        const uint32_t expected = slow_crc32(data, size);
        CHECK_INT(fes_crc32(0U, data, size), expected);
        CHECK_INT(fes_crc32(fes_crc32(0U, data, split), data + split, size - split), expected);
    }
}

static void test_raw_module(void) {
    bytes_t module = minimal_module(NULL);
    fes_cart_info_t info;
    CHECK_INT(fes_cart_inspect(module.data, module.size, &info), FES_OK);
    CHECK_INT(info.format, FES_CART_FORMAT_WASM);
    CHECK_INT(info.wasm_size, module.size);
    CHECK(!info.has_meta);
    CHECK_INT(info.memory_min_pages, 1);
    CHECK_INT(info.memory_max_pages, FES_NO_MEMORY_LIMIT);
    uint8_t hash[FES_SHA256_BYTES];
    fes_sha256(module.data, module.size, hash);
    CHECK(memcmp(hash, info.sha256, sizeof(hash)) == 0);
    char key[33];
    for (size_t i = 0U; i < 16U; ++i) {
        (void)snprintf(key + 2U * i, 3U, "%02x", hash[i]);
    }
    CHECK(strcmp(info.key, key) == 0);

    fes_console_t* console = console_new(false);
    CHECK(fes_get_cart_info(console) == NULL);
    CHECK_INT(fes_step_frame(console), FES_ERR_NO_CARTRIDGE);
    CHECK_INT(fes_load_cartridge(console, module.data, module.size), FES_OK);
    CHECK(fes_get_cart_info(console) != NULL);
    console_step(console, 1U);

    /* Every truncation is refused, and the loaded cartridge survives. */
    for (size_t size = 0U; size < module.size; ++size) {
        uint8_t* copy = (uint8_t*)malloc(size + 1U); /* Exact size, so that ASan sees overreads. */
        REQUIRE(copy != NULL);
        memcpy(copy, module.data, size);
        CHECK(fes_load_cartridge(console, copy, size) != FES_OK);
        free(copy);
    }
    CHECK(strcmp(fes_get_cart_info(console)->key, key) == 0);
    console_step(console, 1U);
    CHECK_INT(fes_get_frame_count(console), 2);

    static const char text[] = "#!/bin/sh";
    CHECK_INT(fes_load_cartridge(console, text, sizeof(text)), FES_ERR_BAD_FORMAT);
    CHECK_INT(fes_load_cartridge(console, NULL, 0U), FES_ERR_INVALID_ARG);
    fes_unload_cartridge(console);
    CHECK(fes_get_cart_info(console) == NULL);
    fes_destroy(console);
    bytes_free(&module);
}

/* ---- PNG ---- */

static void png_chunk(bytes_t* out, const char type[5], const void* data, size_t size) {
    bytes_u32be(out, (uint32_t)size);
    const size_t start = out->size;
    bytes_add(out, type, 4U);
    bytes_add(out, data, size);
    bytes_u32be(out, slow_crc32(out->data + start, 4U + size));
}

static bytes_t fesc_payload(const bytes_t* module) {
    bytes_t p = {NULL, 0U, 0U};
    bytes_u8(&p, 1U); /* version */
    bytes_u8(&p, 0U); /* compression */
    bytes_u8(&p, 0U);
    bytes_u8(&p, 0U);
    bytes_u32le(&p, (uint32_t)module->size);
    bytes_u32le(&p, slow_crc32(module->data, module->size));
    bytes_add(&p, module->data, module->size);
    return p;
}

static void png_begin(bytes_t* out) {
    static const uint8_t signature[8] = {0x89U, 'P', 'N', 'G', '\r', '\n', 0x1AU, '\n'};
    static const uint8_t ihdr[13] = {0U, 0U, 0U, 1U, 0U, 0U, 0U, 1U, 8U, 0U, 0U, 0U, 0U};
    bytes_add(out, signature, sizeof(signature));
    png_chunk(out, "IHDR", ihdr, sizeof(ihdr));
}

static void png_end(bytes_t* out) {
    /* A 1x1 gray pixel: zlib stream of the bytes 00 80. */
    static const uint8_t idat[10] = {
        0x78U, 0x01U, 0x63U, 0x68U, 0x00U, 0x00U, 0x00U, 0x82U, 0x00U, 0x81U
    };
    png_chunk(out, "IDAT", idat, sizeof(idat));
    png_chunk(out, "IEND", NULL, 0U);
}

/* Builds a PNG with `count` copies of the chunk and returns the result of loading it. */
static fes_status_t load_png(const bytes_t* payload, int count) {
    bytes_t png = {NULL, 0U, 0U};
    png_begin(&png);
    for (int i = 0; i < count; ++i) {
        png_chunk(&png, "feSC", payload->data, payload->size);
    }
    png_end(&png);
    fes_console_t* console = console_new(false);
    const fes_status_t status = fes_load_cartridge(console, png.data, png.size);
    if (status == FES_OK) {
        CHECK_INT(fes_get_cart_info(console)->format, FES_CART_FORMAT_PNG);
        console_step(console, 1U);
    } else {
        CHECK(fes_get_cart_info(console) == NULL);
        CHECK(fes_get_last_error(console)[0] != '\0');
    }
    fes_destroy(console);
    bytes_free(&png);
    return status;
}

/* A PNG needs pixels, and nothing inside its end marker. */
static void test_png_structure(void) {
    bytes_t module = minimal_module(NULL);
    bytes_t payload = fesc_payload(&module);
    for (int i = 0; i < 4; ++i) {
        bytes_t png = {NULL, 0U, 0U};
        png_begin(&png);
        png_chunk(&png, "feSC", payload.data, payload.size);
        if ((i & 1) != 0) {
            png_chunk(&png, "IDAT", "x", 1U);
        }
        png_chunk(&png, "IEND", "x", (i & 2) != 0 ? 0U : 1U);
        fes_cart_info_t info;
        CHECK_INT(
            fes_cart_inspect(png.data, png.size, &info), i == 3 ? FES_OK : FES_ERR_BAD_FORMAT
        );
        bytes_free(&png);
    }
    bytes_free(&payload);
    bytes_free(&module);
}

static void test_png(void) {
    bytes_t module = minimal_module("{\"schema\":1,\"id\":\"png-cart\"}");
    bytes_t payload = fesc_payload(&module);
    CHECK_INT(load_png(&payload, 1), FES_OK);
    CHECK_INT(load_png(&payload, 0), FES_ERR_BAD_FORMAT);
    CHECK_INT(load_png(&payload, 2), FES_ERR_BAD_FORMAT);

    /* The identity comes from the module, not from the container. */
    bytes_t png = {NULL, 0U, 0U};
    png_begin(&png);
    png_chunk(&png, "tEXt", "Comment\0hello", 13U);
    png_chunk(&png, "feSC", payload.data, payload.size);
    png_end(&png);
    fes_cart_info_t raw_info;
    fes_cart_info_t png_info;
    CHECK_INT(fes_cart_inspect(module.data, module.size, &raw_info), FES_OK);
    CHECK_INT(fes_cart_inspect(png.data, png.size, &png_info), FES_OK);
    CHECK(memcmp(raw_info.sha256, png_info.sha256, sizeof(raw_info.sha256)) == 0);
    CHECK(strcmp(png_info.key, "png-cart") == 0);

    /* Any damaged byte is found: the chunk CRCs cover everything but the framing. */
    for (size_t i = 0U; i < png.size; ++i) {
        png.data[i] ^= 0x10U;
        CHECK(fes_cart_inspect(png.data, png.size, &png_info) != FES_OK);
        png.data[i] ^= 0x10U;
    }
    for (size_t size = 0U; size < png.size; ++size) {
        uint8_t* copy = (uint8_t*)malloc(size + 1U);
        REQUIRE(copy != NULL);
        memcpy(copy, png.data, size);
        CHECK(fes_cart_inspect(copy, size, &png_info) != FES_OK);
        free(copy);
    }
    /* IEND is the final chunk, including when a second cartridge follows it. */
    const size_t end = png.size;
    png_chunk(&png, "IEND", NULL, 0U);
    CHECK_INT(fes_cart_inspect(png.data, png.size, &png_info), FES_ERR_BAD_FORMAT);
    png.size = end;
    png_chunk(&png, "feSC", payload.data, payload.size);
    CHECK_INT(fes_cart_inspect(png.data, png.size, &png_info), FES_ERR_BAD_FORMAT);
    bytes_free(&png);

    /* Damage inside a chunk whose own CRC is correct. */
    static const struct {
        size_t offset;
        fes_status_t status;
    } damages[] = {
        {0U, FES_ERR_UNSUPPORTED}, /* version */
        {1U, FES_ERR_UNSUPPORTED}, /* compression */
        {2U, FES_ERR_UNSUPPORTED}, /* flags */
        {4U, FES_ERR_BAD_FORMAT},  /* size */
        {8U, FES_ERR_BAD_FORMAT},  /* CRC */
        {20U, FES_ERR_BAD_FORMAT}, /* module */
    };
    for (size_t i = 0U; i < sizeof(damages) / sizeof(damages[0]); ++i) {
        payload.data[damages[i].offset] ^= 0x40U;
        CHECK_INT(load_png(&payload, 1), damages[i].status);
        payload.data[damages[i].offset] ^= 0x40U;
    }
    payload.size = 11U;
    CHECK_INT(load_png(&payload, 1), FES_ERR_BAD_FORMAT);
    bytes_free(&payload);
    bytes_free(&module);
}

/* ---- Metadata ---- */

static fes_cart_info_t inspect_meta(const char* meta) {
    bytes_t module = minimal_module(meta);
    fes_cart_info_t info;
    REQUIRE(fes_cart_inspect(module.data, module.size, &info) == FES_OK);
    bytes_free(&module);
    return info;
}

static void test_meta(void) {
    fes_cart_info_t info = inspect_meta(
        " { \"schema\" : 1, \"id\": \"org.fes.super-fes_bros\", \"title\": \"Super \\\"FES\\\" "
        "\\u30d5\\uD83C\\uDFAE\", \"author\": \"FES Team\", \"version\": \"0.1.0\", "
        "\"extra\": {\"list\": [1, -2.5e3, true, null, \"x\", -0, 0.5E-7, 10e+2, false], \"empty\": {}}, "
        "\"save_bytes\": 4096 }\n"
    );
    CHECK(info.has_meta);
    CHECK(strcmp(info.id, "org.fes.super-fes_bros") == 0);
    CHECK(strcmp(info.key, info.id) == 0);
    CHECK(strcmp(info.title, "Super \"FES\" \xE3\x83\x95\xF0\x9F\x8E\xAE") == 0);
    CHECK(strcmp(info.author, "FES Team") == 0);
    CHECK(strcmp(info.version, "0.1.0") == 0);
    CHECK_INT(info.save_bytes, 4096);
    info = inspect_meta("{\"save_bytes\":4294967295}");
    CHECK(info.has_meta);
    CHECK_INT(info.save_bytes, UINT32_MAX);
    /* Depth starts at zero for the unknown member and includes its scalar leaf. */
    for (int depth = 15; depth <= 16; ++depth) {
        char nested[80];
        (void)snprintf(
            nested, sizeof(nested), "{\"x\":%.*s0%.*s}", depth, "[[[[[[[[[[[[[[[[",
            depth, "]]]]]]]]]]]]]]]]"
        );
        CHECK_INT(inspect_meta(nested).has_meta, depth == 15);
    }

    /* IDs become file names: anything that is not a plain name falls back to the hash. */
    static const char* const bad_ids[] = {
        "", "..", ".hidden", "../../etc/passwd", "a/b", "a\\\\b", "-rf", "a b", "caf\xC3\xA9",
        "0123456789012345678901234567890123456789012345678901234567890123x",
    };
    for (size_t i = 0U; i < sizeof(bad_ids) / sizeof(bad_ids[0]); ++i) {
        char meta[128];
        (void)snprintf(meta, sizeof(meta), "{\"schema\":1,\"id\":\"%s\"}", bad_ids[i]);
        info = inspect_meta(meta);
        CHECK(info.has_meta && info.id[0] == '\0' && strlen(info.key) == 32U);
    }

    /* Malformed metadata is ignored as a whole; the cartridge still loads. */
    static const char* const bad_metas[] = {
        "", "{", "[]", "{\"schema\":2,\"id\":\"a\"}", "{\"id\":\"a\"} x", "{\"id\":\"a\",}",
        "{\"id\":\"a\",\"save_bytes\":-1}", "{\"id\":\"a\",\"save_bytes\":4294967296}",
        "{\"id\":\"a\",\"title\":\"\\uD800\"}", "{\"id\":\"a\",\"title\":\"\\q\"}",
        "{\"id\":\"a\",\"x\":[[[[[[[[[[[[[[[[[[[[1]]]]]]]]]]]]]]]]]]]]}",
        "{\"id\":\"a\",\"title\":\"unterminated", "{\"id\":\"a\",\"save_bytes\":01}",
        "{\"id\":\"a\",\"save_bytes\":1.0}", "{\"schema\":01,\"id\":\"a\"}",
        /* Unknown fields must be valid JSON as well. */
        "{\"id\":\"a\",\"x\":nul}", "{\"id\":\"a\",\"x\":truex}", "{\"id\":\"a\",\"x\":[fals]}",
        "{\"id\":\"a\",\"x\":01}", "{\"id\":\"a\",\"x\":-}", "{\"id\":\"a\",\"x\":1.}",
        "{\"id\":\"a\",\"x\":.5}", "{\"id\":\"a\",\"x\":+1}", "{\"id\":\"a\",\"x\":1e}",
        "{\"id\":\"a\",\"x\":1e+-2}", "{\"id\":\"a\",\"x\":--1}",
    };
    for (size_t i = 0U; i < sizeof(bad_metas) / sizeof(bad_metas[0]); ++i) {
        info = inspect_meta(bad_metas[i]);
        CHECK(!info.has_meta && info.id[0] == '\0' && info.save_bytes == 0U);
    }

    /* Overlong and invalid text is cut or replaced, but always valid UTF-8. */
    char meta[512] = "{\"title\":\"";
    for (int i = 0; i < 60; ++i) {
        (void)strcat(meta, "\xE3\x83\x95");
    }
    (void)strcat(meta, "\",\"author\":\"\xFF\xC3\"}");
    info = inspect_meta(meta);
    CHECK_INT(strlen(info.title), 126); /* 42 characters of 3 bytes. */
    CHECK(strcmp(info.author, "??") == 0);
}

int main(void) {
    RUN(test_hashes);
    RUN(test_raw_module);
    RUN(test_png);
    RUN(test_png_structure);
    RUN(test_meta);
    return test_finish();
}
