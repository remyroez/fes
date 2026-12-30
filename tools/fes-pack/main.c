#include "embed.h"
#include "names.h"
#include "output.h"
#include "png.h"

#include <fes/console.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char usage[] =
    "Usage:\n"
    "  fes-pack pack <in.wasm|in.fes> [--cover <cover.png>] -o <out.fes.png>\n"
    "  fes-pack unpack <in.fes.png> -o <out.fes>\n"
    "  fes-pack inspect <in.wasm|in.fes|in.fes.png> [--json]\n"
    "  fes-pack embed <in.bin> --lang <c|cpp|rust|zig> --name <symbol> [-o <out>]\n"
    "  fes-pack --help | --version\n"
    "Checks cartridge structure without booting the game or decoding PNG pixels.\n";

static buffer_t read_file(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) {
        perror(path);
        return (buffer_t){0};
    }
    long n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (n < 0 || (uintmax_t)n > SIZE_MAX || fseek(f, 0, SEEK_SET)) {
        fprintf(stderr, "fes-pack: cannot determine file size: %s\n", path);
        fclose(f);
        return (buffer_t){0};
    }
    size_t size = (size_t)n;
    uint8_t* data = malloc(size ? size : 1);
    bool ok = data && fread(data, 1, size, f) == size && fgetc(f) == EOF && !ferror(f);
    if (fclose(f) || !ok) {
        fprintf(stderr, "fes-pack: cannot read %s (%zu bytes)\n", path, size);
        free(data);
        return (buffer_t){0};
    }
    return (buffer_t){data, size};
}

/* A null `path` means the standard output. */
static bool write_file(const char* path, buffer_t bytes, const char* const* inputs, size_t count) {
    output_t out;
    if (!bytes.data) {
        return false;
    }
    bool ok = output_open(&out, path, inputs, count);
    if (ok) {
        (void)fwrite(bytes.data, 1, bytes.size, out.file); /* output_close() checks for errors. */
        ok = output_close(&out, true);
    }
    if (!ok) {
        fprintf(stderr, "fes-pack: %s\n", out.error);
    }
    return ok;
}

static void quoted(const char* text) {
    putchar('"');
    for (; *text; ++text) {
        unsigned char c = (unsigned char)*text;
        if (c < 32 || c == 127) {
            printf("\\u%04x", (unsigned)c);
        } else {
            if (c == '"' || c == '\\') {
                putchar('\\');
            }
            putchar(c);
        }
    }
    putchar('"');
}

static bool inspect(const fes_cart_info_t* info, size_t size, bool json) {
    const char* format = info->format == FES_CART_FORMAT_PNG ? "FES PNG" : "WASM";
    printf(json ? "{\"format\":\"%s\",\"size\":%zu,\"wasm_size\":%zu,\"sha256\":\""
                : "Format: %s\nSize: %zu bytes\nWASM size: %zu bytes\nSHA-256: ",
           format, size, info->wasm_size);
    for (size_t i = 0; i < sizeof(info->sha256); ++i) {
        printf("%02x", (unsigned)info->sha256[i]);
    }
    printf(json ? "\",\"id\":\"%s\",\"title\":" : "\nID: %s\ntitle: ", info->key);
    quoted(info->title);
    fputs(json ? ",\"author\":" : "\nauthor: ", stdout);
    quoted(info->author);
    fputs(json ? ",\"version\":" : "\nversion: ", stdout);
    quoted(info->version);
    printf(json ? ",\"save_bytes\":%" PRIu32 "}\n" : "\nsave_bytes: %" PRIu32 "\n",
           info->save_bytes);
    output_t out;
    if (!output_open(&out, NULL, NULL, 0) || !output_close(&out, true)) {
        fprintf(stderr, "fes-pack: %s\n", out.error);
        return false;
    }
    return true;
}

static bool embed(buffer_t input, const char* input_path, const char* lang, const char* name,
                  const char* path) {
    language_t language;
    if (!language_from_text(lang, &language)) {
        fprintf(stderr, "fes-pack: --lang must be c, cpp, rust or zig\n");
        return false;
    }
    const char* problem = NULL;
    buffer_t source = embed_source(language, name, input, &problem);
    if (!source.data) {
        fprintf(stderr, "fes-pack: --name %s %s\n", name ? name : "", problem);
        return false;
    }
    const bool ok = write_file(path, source, &input_path, 1);
    free(source.data);
    return ok;
}

typedef struct {
    const char *input, *output, *cover, *lang, *name;
    bool json;
} options_t;

static bool run(const char* cmd, buffer_t input, options_t opt) {
    if (!strcmp(cmd, "embed")) {
        return embed(input, opt.input, opt.lang, opt.name, opt.output);
    }
    const char* const inputs[] = {opt.input, opt.cover};
    fes_cart_info_t info;
    fes_status_t status = fes_cart_inspect(input.data, input.size, &info);
    if (status != FES_OK) {
        fprintf(stderr, "fes-pack: invalid cartridge: %s\n", fes_status_string(status));
        return false;
    }
    if (!strcmp(cmd, "inspect")) {
        return inspect(&info, input.size, opt.json);
    }
    if (!strcmp(cmd, "unpack")) {
        if (info.format != FES_CART_FORMAT_PNG) {
            fprintf(stderr, "fes-pack: unpack requires a FES PNG\n");
            return false;
        }
        return write_file(opt.output, unpack_png(input), inputs, 2);
    }
    if (info.format != FES_CART_FORMAT_WASM) {
        fprintf(stderr, "fes-pack: pack requires raw WASM\n");
        return false;
    }
    buffer_t cover = {0};
    if (opt.cover) {
        cover = read_file(opt.cover);
        if (!cover.data) {
            return false;
        }
    }
    const char* error = NULL;
    buffer_t png = pack_png(input, cover, &error);
    free(cover.data);
    if (!png.data) {
        fprintf(stderr, "fes-pack: %s\n", error);
        return false;
    }
    bool ok = write_file(opt.output, png, inputs, 2);
    free(png.data);
    return ok;
}

int main(int argc, char** argv) {
    if (argc == 2 && !strcmp(argv[1], "--help")) {
        fputs(usage, stdout);
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--version")) {
        printf("fes-pack %d.%d.%d\n", FES_VERSION_MAJOR, FES_VERSION_MINOR, FES_VERSION_PATCH);
        return 0;
    }
    if (argc < 3) {
        goto invalid;
    }
    const char* cmd = argv[1];
    bool packing = !strcmp(cmd, "pack");
    bool inspecting = !strcmp(cmd, "inspect");
    bool embedding = !strcmp(cmd, "embed");
    if (!packing && !inspecting && !embedding && strcmp(cmd, "unpack")) {
        goto invalid;
    }
    options_t opt = {.input = argv[2]};
    for (int i = 3; i < argc; ++i) {
        const char* arg = argv[i];
        const char** field = NULL;
        if (inspecting && !strcmp(arg, "--json") && !opt.json) {
            opt.json = true;
            continue;
        }
        if (!inspecting && !strcmp(arg, "-o")) {
            field = &opt.output;
        } else if (packing && !strcmp(arg, "--cover")) {
            field = &opt.cover;
        } else if (embedding && !strcmp(arg, "--lang")) {
            field = &opt.lang;
        } else if (embedding && !strcmp(arg, "--name")) {
            field = &opt.name;
        }
        if (!field || *field || ++i == argc) {
            goto invalid;
        }
        *field = argv[i];
    }
    if (!inspecting && !embedding && !opt.output) {
        goto invalid;
    }
    buffer_t input = read_file(argv[2]);
    bool ok = input.data && run(cmd, input, opt);
    free(input.data);
    return ok ? 0 : 1;

invalid:
    fputs(usage, stderr);
    return 2;
}
