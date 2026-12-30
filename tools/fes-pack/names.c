#include "names.h"

#include <stddef.h>
#include <string.h>

/* Every list starts and ends with a space, and has exactly one between two words. */

/* C11 and C23. Words that start with an underscore are rejected anyway. */
static const char c_keywords[] =
    " alignas alignof asm auto bool break case char const constexpr continue default do double else"
    " enum extern false float for goto if inline int long nullptr register restrict return short"
    " signed sizeof static static_assert struct switch thread_local true typedef typeof"
    " typeof_unqual union unsigned void volatile while ";

/* C++20 and C++26, with alternative tokens. */
static const char cpp_keywords[] =
    " alignas alignof and and_eq asm auto bitand bitor bool break case catch char char8_t char16_t"
    " char32_t class compl concept const consteval constexpr constinit const_cast continue"
    " contract_assert co_await co_return co_yield decltype default delete do double dynamic_cast"
    " else enum explicit export extern false float for friend goto if inline int long mutable"
    " namespace new noexcept not not_eq nullptr operator or or_eq private protected public register"
    " reinterpret_cast requires return short signed sizeof static static_assert static_cast struct"
    " switch template this thread_local throw true try typedef typeid typename union unsigned using"
    " virtual void volatile wchar_t while xor xor_eq std ";

/* <stddef.h>, <stdint.h>, main(), and macros that GNU modes define. */
static const char c_library[] =
    " NULL i386 linux main max_align_t nullptr_t offsetof ptrdiff_t rsize_t size_t unix unreachable"
    " wchar_t ";

/* Strict and reserved, up to the 2024 edition. */
static const char rust_keywords[] =
    " Self _ abstract as async await become box break const continue crate do dyn else enum extern"
    " false final fn for gen if impl in let loop macro match mod move mut override priv pub ref"
    " return self static struct super trait true try type typeof unsafe unsized use virtual where"
    " while yield ";

/* Keywords, and primitives, which declarations must not shadow. */
static const char zig_keywords[] =
    " _ addrspace align allowzero and anyframe anytype asm async await break callconv catch comptime"
    " const continue defer else enum errdefer error export extern fn for if inline linksection"
    " noalias noinline nosuspend opaque or orelse packed pub resume return struct suspend switch"
    " test threadlocal try union unreachable usingnamespace var volatile while"
    " anyerror anyopaque bool c_char c_int c_long c_longdouble c_longlong c_short c_uint c_ulong"
    " c_ulonglong c_ushort comptime_float comptime_int f128 f16 f32 f64 f80 false isize noreturn"
    " null true type undefined usize void ";

bool language_from_text(const char* text, language_t* out) {
    static const char* const names[] = {"c", "cpp", "rust", "zig"};
    for (size_t i = 0; text && i < sizeof(names) / sizeof(names[0]); ++i) {
        if (!strcmp(text, names[i])) {
            *out = (language_t)i;
            return true;
        }
    }
    return false;
}

static bool is_identifier(const char* name) {
    if (!name || !*name) {
        return false;
    }
    for (const char* p = name; *p; ++p) {
        if (*p != '_' && !(*p >= 'a' && *p <= 'z') && !(*p >= 'A' && *p <= 'Z') &&
            !(p != name && *p >= '0' && *p <= '9')) {
            return false;
        }
    }
    return true;
}

/* `name` contains no space. */
static bool is_listed(const char* list, const char* name) {
    const size_t length = strlen(name);
    for (const char* p = list; (p = strstr(p, name)) != NULL; ++p) {
        if (p[-1] == ' ' && p[length] == ' ') {
            return true;
        }
    }
    return false;
}

static bool starts_with(const char* name, const char* start) {
    return !strncmp(name, start, strlen(start));
}

static bool ends_with(const char* name, const char* end) {
    const size_t length = strlen(name);
    const size_t end_length = strlen(end);
    return length >= end_length && !strcmp(name + length - end_length, end);
}

/* Everything that <stdint.h> may define, now or in the future. */
static bool is_in_stdint(const char* name) {
    if ((starts_with(name, "int") || starts_with(name, "uint")) && ends_with(name, "_t")) {
        return true;
    }
    static const char* const starts[] = {"INT", "UINT", "PTRDIFF_", "SIG_ATOMIC_",
                                         "SIZE_", "WCHAR_", "WINT_"};
    static const char* const ends[] = {"_C", "_MAX", "_MIN", "_WIDTH"};
    for (size_t i = 0; i < sizeof(starts) / sizeof(starts[0]); ++i) {
        for (size_t j = 0; j < sizeof(ends) / sizeof(ends[0]); ++j) {
            if (starts_with(name, starts[i]) && ends_with(name, ends[j])) {
                return true;
            }
        }
    }
    return false;
}

/* Zig's integer types: u8, i32, u7, ... */
static bool is_zig_integer(const char* name) {
    return (*name == 'i' || *name == 'u') && name[1] &&
           strspn(name + 1, "0123456789") == strlen(name + 1);
}

const char* name_problem(language_t language, const char* name) {
    static const char keyword[] = "is a reserved word";
    static const char reserved[] = "is reserved for the compiler and the standard library";
    static const char library[] = "is already defined by the standard library";
    if (!is_identifier(name)) {
        return "must match [A-Za-z_][A-Za-z0-9_]*";
    }
    switch (language) {
    case LANG_C:
    case LANG_CPP:
        if (is_listed(language == LANG_C ? c_keywords : cpp_keywords, name)) {
            return keyword;
        }
        /* C++ reserves two underscores anywhere. */
        if (*name == '_' || (language == LANG_CPP && strstr(name, "__"))) {
            return reserved;
        }
        return is_listed(c_library, name) || is_in_stdint(name) ? library : NULL;
    case LANG_RUST:
        /* The output is in upper case, but users refer to the name they gave. */
        return is_listed(rust_keywords, name) ? keyword : NULL;
    case LANG_ZIG:
        return is_listed(zig_keywords, name) || is_zig_integer(name) ? keyword : NULL;
    }
    return NULL;
}
