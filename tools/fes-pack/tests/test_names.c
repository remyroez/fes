#include "fes-pack/names.h"

#include <stdio.h>
#include <string.h>

static int failures;

/* `names` are separated by single spaces. */
static void check(const char* lang, bool usable, const char* names) {
    language_t language;
    if (!language_from_text(lang, &language)) {
        printf("%s is unknown\n", lang);
        ++failures;
        return;
    }
    while (*names) {
        char name[64];
        const size_t length = strcspn(names, " ");
        (void)snprintf(name, sizeof(name), "%.*s", (int)length, names);
        if ((name_problem(language, name) == NULL) != usable) {
            printf("%s: %s should be %s\n", lang, name, usable ? "accepted" : "rejected");
            ++failures;
        }
        names += length + (names[length] == ' ');
    }
}

int main(void) {
    static const char* const langs[] = {"c", "cpp", "rust", "zig"};
    for (size_t i = 0; i < sizeof(langs) / sizeof(langs[0]); ++i) {
        check(langs[i], true, "Tile_1 tile TILE t kTile classes interior fnord");
        check(langs[i], false, "1a a-b a. \xC3\xA9 const extern");
        language_t language;
        if (!language_from_text(langs[i], &language) || !name_problem(language, "") ||
            !name_problem(language, NULL) || !name_problem(language, "int while")) {
            printf("%s: a name that is none was accepted\n", langs[i]);
            ++failures;
        }
    }
    check("c", false,
          "alignas while int typeof constexpr _Bool _Tile _tile __tile _ main NULL size_t uint8_t"
          " int_tile_t SIZE_MAX UINT8_C INT_MAX offsetof");
    check("c", true, "class fn pub Self u8 tile__a size SIZE uint8 ints_t2 template");
    check("cpp", false,
          "alignas xor_eq std class int and co_await char8_t _Tile _tile __tile tile__a wchar_t"
          " uint8_t NULL main");
    check("cpp", true, "restrict fn pub u8 Self tile_a_");
    check("rust", false, "Self yield _ fn self crate dyn async try gen");
    check("rust", true, "class int while_ _tile tile__a u8 size_t");
    check("zig", false,
          "_ void addrspace fn pub comptime error test u8 i7 u65535 usize f32 type null undefined"
          " anyopaque c_int");
    check("zig", true, "class int _tile tile__a u i8x unsigned");
    language_t language;
    if (language_from_text(NULL, &language) || language_from_text("java", &language)) {
        puts("an unknown language was accepted");
        ++failures;
    }
    return failures != 0;
}
