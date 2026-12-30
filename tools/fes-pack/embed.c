#include "embed.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#  define PRINTF_LIKE(format_index, first_arg) \
      __attribute__((format(printf, format_index, first_arg)))
#else
#  define PRINTF_LIKE(format_index, first_arg)
#endif

typedef struct text {
    char* data;
    size_t size;
    size_t capacity;
    bool ok;
} text_t;

static void add(text_t* text, const char* format, ...) PRINTF_LIKE(2, 3);

static void add(text_t* text, const char* format, ...) {
    /* Twice at most: the first attempt says how much room is missing. */
    while (text->ok) {
        const size_t room = text->capacity - text->size;
        va_list args;
        va_start(args, format);
        const int length = vsnprintf(text->data + text->size, room, format, args);
        va_end(args);
        if (length >= 0 && (size_t)length < room) {
            text->size += (size_t)length;
            return;
        }
        const size_t needed = length < 0 ? SIZE_MAX : (size_t)length + 1U;
        if (needed > SIZE_MAX / 2U - text->capacity) {
            text->ok = false;
            return;
        }
        const size_t capacity = 2U * text->capacity + needed;
        char* data = realloc(text->data, capacity);
        if (!data) {
            text->ok = false;
            return;
        }
        text->data = data;
        text->capacity = capacity;
    }
}

buffer_t embed_source(language_t language, const char* name, buffer_t input, const char** error) {
    *error = name_problem(language, name);
    if (*error) {
        return (buffer_t){0};
    }
    text_t text = {malloc(256U), 0U, 256U, true};
    text.ok = text.data != NULL;
    const bool c = language == LANG_C;
    const bool cpp = language == LANG_CPP;
    const bool rust = language == LANG_RUST;
    if (c || cpp) {
        /* The name comes last: "tile_" and a suffix "_H" would make two underscores, which C++
         * reserves. Names stay as they are, so that different arrays have different guards. */
        add(&text, "#ifndef FES_EMBED_H_%s\n#define FES_EMBED_H_%s\n", name, name);
    }
    if (c) {
        add(&text, "#include <stddef.h>\n#include <stdint.h>\n\nstatic const uint8_t %s[] = {",
            name);
        /* C11 has no zero-length array. The logical size remains zero. */
        if (!input.size) {
            add(&text, " 0 /* empty */ ");
        }
    } else if (cpp) {
        add(&text, "#include <array>\n#include <cstdint>\n\n"
                   "inline constexpr std::array<std::uint8_t, %zu> %s = {", input.size, name);
    } else if (rust) {
        add(&text, "pub const ");
        for (const char* p = name; *p; ++p) {
            add(&text, "%c", *p >= 'a' && *p <= 'z' ? *p - 'a' + 'A' : *p);
        }
        add(&text, ": &[u8] = &[");
    } else {
        add(&text, "pub const %s = [_]u8{", name);
    }
    for (size_t i = 0; i < input.size; ++i) {
        add(&text, "%s0x%02x,", i % 12 == 0 ? "\n    " : " ", (unsigned)input.data[i]);
    }
    if (input.size) {
        add(&text, "\n");
    }
    add(&text, rust ? "];\n" : "};\n");
    if (c) {
        add(&text, "static const size_t %s_size = %zu;\n", name, input.size);
    }
    if (c || cpp) {
        add(&text, "#endif\n");
    }
    if (!text.ok) {
        free(text.data);
        *error = "needs more memory than there is";
        return (buffer_t){0};
    }
    return (buffer_t){(uint8_t*)text.data, text.size};
}
