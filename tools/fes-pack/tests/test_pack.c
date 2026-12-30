#include <fes/console.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); \
} } while (0)

/* One page and two empty exported functions of type () -> (). */
#define META "{\"id\":\"pack.test\",\"title\":\"A\\\"B\",\"author\":\"C\",\"version\":\"1\",\"save_bytes\":32}"
static const uint8_t wasm[] =
    "\0asm\1\0\0\0"
    "\1\4\1\x60\0\0"
    "\3\3\2\0\0"
    "\5\3\1\0\1"
    "\7\42\3\6memory\2\0\10" "fes_init\0\0\12" "fes_update\0\1"
    "\12\7\2\2\0\13\2\0\13"
    "\0\0\10" "fes.meta" META;

static const uint8_t cover[] = {
    137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82,
    0, 0, 0, 1, 0, 0, 0, 1, 8, 0, 0, 0, 0, 58, 126, 155, 85,
    0, 0, 0, 10, 73, 68, 65, 84, 120, 156, 99, 88, 5, 0, 0, 172,
    0, 171, 102, 11, 228, 107, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130
};

static void write_bytes(const char* path, const uint8_t* p, size_t n) {
    FILE* f = fopen(path, "wb");
    CHECK(f);
    CHECK(fwrite(p, 1, n, f) == n);
    CHECK(fclose(f) == 0);
}

static void fixtures(void) {
    uint8_t module[sizeof(wasm) - 1];
    memcpy(module, wasm, sizeof(module));
    module[sizeof(module) - sizeof(META) - 9] = sizeof(META) - 1 + 9;
    write_bytes("game.fes", module, sizeof(module));
    write_bytes("asset.bin", (const uint8_t*)"\0\x7f\x80\xff", 4);
    write_bytes("empty.bin", cover, 0);
    write_bytes("cover.png", cover, sizeof(cover));

    uint8_t bad[sizeof(cover) + 1] = {0};
    memcpy(bad, cover, sizeof(cover));
    write_bytes("after.png", bad, sizeof(bad));
    bad[29] ^= 1;
    write_bytes("crc.png", bad, sizeof(cover));
    memcpy(bad + 33, cover + sizeof(cover) - 12, 12);
    memcpy(bad, cover, 33);
    write_bytes("no-idat.png", bad, 45);
    memcpy(bad, cover, 8);
    memcpy(bad + 8, cover + 33, sizeof(cover) - 33);
    write_bytes("no-ihdr.png", bad, sizeof(cover) - 25);
}

static void verify(const char* path, bool custom) {
    static uint8_t png[1024 * 1024];
    FILE* f = fopen(path, "rb");
    CHECK(f);
    size_t n = fread(png, 1, sizeof(png), f);
    CHECK(feof(f) && !ferror(f));
    CHECK(fclose(f) == 0);
    fes_cart_info_t info;
    CHECK(fes_cart_inspect(png, n, &info) == FES_OK);
    CHECK(info.format == FES_CART_FORMAT_PNG && info.wasm_size == sizeof(wasm) - 1);
    CHECK(info.has_meta && !strcmp(info.key, "pack.test") && info.save_bytes == 32);
    fes_console_t* console = NULL;
    CHECK(fes_create(NULL, &console) == FES_OK);
    CHECK(fes_load_cartridge(console, png, n) == FES_OK);
    CHECK(fes_step_frame(console) == FES_OK && fes_get_frame_count(console) == 1);
    fes_destroy(console);

    size_t len = 24 + info.wasm_size;
    CHECK(n >= len + 12);
    uint8_t* chunk = png + n - 12 - len;
    CHECK(!memcmp(chunk + 4, "feSC\1\0\0\0", 8));
    if (custom) {
        CHECK(n == sizeof(cover) + len);
        CHECK(!memcmp(png, cover, sizeof(cover) - 12));
        CHECK(!memcmp(png + n - 12, cover + sizeof(cover) - 12, 12));
        write_bytes("trailing.png", png, n + 1);
        png[n - 13] ^= 1;
        write_bytes("broken.png", png, n);
        png[n - 13] ^= 1;
        memmove(chunk + len, chunk, len + 12);
        write_bytes("duplicate.png", png, n + len);
    }
}

int main(int argc, char** argv) {
    (void)argv;
    if (argc == 1) {
        fixtures();
    } else {
        verify("default.png", false);
        verify("custom.png", true);
    }
    return 0;
}
